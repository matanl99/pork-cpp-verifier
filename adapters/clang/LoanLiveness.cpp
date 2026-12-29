// Liveness for the loan model (LoanCheck): which variables are used after
// each statement, a write through a reference counted as a use.
#include "TaskThread.hpp"
#include "LoanLiveness.hpp"
#include "LibraryOrigin.hpp"
#include "LoanModel.hpp"
#include "TryPaths.hpp"

#include <clang/AST/DynamicRecursiveASTVisitor.h>
#include <clang/Analysis/Analyses/LiveVariables.h>
#include <clang/Analysis/AnalysisDeclContext.h>
#include <clang/Analysis/CFG.h>

#include <algorithm>
#include <map>
#include <set>

using namespace clang;

namespace pork::loancheck {

namespace {

// --- Liveness ----------------------------------------------------------------

// Clang counts `r = 3` as a definition of r, not a use, also when r is a
// reference: the assignment is then a write through r, and the loan r carries
// must live up to it (`int& r = v[0]; v.push_back(1); r = 3;`). For reference
// variables that are assigned, every occurrence is counted here as a use
// (backwards over the CFG, dead at the declaration).
void referencesWrittenThrough(AnalysisDeclContext& ac, std::map<const Stmt*, std::set<const VarDecl*>>& out) {
  CFG* cfg = ac.getCFG();
  const Decl* body = ac.getDecl();
  if (cfg == nullptr || body == nullptr || body->getBody() == nullptr) return;
  // The variable that carries the loans for an occurrence: the reference
  // variable itself, or for a binding in `auto& [a, b] = e` the hidden
  // reference variable.
  auto carrier = [](const DeclRefExpr* dr) -> const VarDecl* {
    const VarDecl* vd = dyn_cast<VarDecl>(dr->getDecl());
    if (const auto* b = dyn_cast<BindingDecl>(dr->getDecl())) vd = dyn_cast_or_null<VarDecl>(b->getDecomposedDecl());
    return vd != nullptr && vd->getType()->isReferenceType() ? vd : nullptr;
  };
  struct Find : DynamicRecursiveASTVisitor {
    std::set<const VarDecl*, SrcLess> found;
    decltype(carrier)& of;
    explicit Find(decltype(carrier)& c) : of(c) {}
    bool VisitBinaryOperator(BinaryOperator* b) override {
      if (!b->isAssignmentOp()) return true;
      if (const auto* dr = dyn_cast<DeclRefExpr>(b->getLHS()->IgnoreParenImpCasts()))
        if (const VarDecl* vd = of(dr)) found.insert(vd);
      return true;
    }
  } find(carrier);
  find.TraverseStmt(body->getBody());
  if (find.found.empty()) return;
  const std::set<const VarDecl*, SrcLess>& refs = find.found;
  std::map<const CFGBlock*, std::set<const VarDecl*, SrcLess>, SrcLess> liveIn;
  for (bool changed = true; changed;) {
    changed = false;
    for (const CFGBlock* b : *cfg) {
      std::set<const VarDecl*, SrcLess> live;
      for (const CFGBlock::AdjacentBlock& succ : b->succs())
        if (const CFGBlock* sb = succ.getReachableBlock())
          if (auto it = liveIn.find(sb); it != liveIn.end()) live.insert(it->second.begin(), it->second.end());
      for (auto e = b->rbegin(); e != b->rend(); ++e) {
        std::optional<CFGStmt> cs = e->getAs<CFGStmt>();
        if (!cs) continue;
        const Stmt* st = cs->getStmt();
        out[st].insert(live.begin(), live.end());
        if (const auto* ds = dyn_cast<DeclStmt>(st))
          for (const Decl* d : ds->decls())
            if (const auto* vd = dyn_cast<VarDecl>(d)) live.erase(vd);
        if (const auto* dr = dyn_cast<DeclRefExpr>(st))
          if (const VarDecl* vd = carrier(dr); vd && refs.contains(vd)) live.insert(vd);
      }
      std::set<const VarDecl*, SrcLess>& in = liveIn[b];
      if (in != live) {
        in = std::move(live);
        changed = true;
      }
    }
  }
}

// `it = v.begin()` with `it` a std iterator: clang counts the left operand
// of a call of operator= as a use, so the old value (and the loans it
// carries) stays live up to the assignment, although the defaulted
// assignment replaces it whole (STN-62). For a local of a standard class
// assigned so (wholeValueAssignment), whose address is not taken, that no
// reference is bound to and that no lambda captures by reference, its
// liveness is computed here: such an assignment kills it, its left operand
// is no use, and every other occurrence in an element is a use.
void wholeValuesKilledAtAssign(AnalysisDeclContext& ac, std::map<const Stmt*, std::set<const VarDecl*>>& out) {
  CFG* cfg = ac.getCFG();
  const Decl* body = ac.getDecl();
  if (cfg == nullptr || body == nullptr || body->getBody() == nullptr) return;
  struct Find : DynamicRecursiveASTVisitor {
    Find() { ShouldVisitImplicitCode = true; }
    std::set<const VarDecl*, SrcLess> assigned;
    std::set<const VarDecl*, SrcLess> aliased;
    std::set<const DeclRefExpr*> lhs;
    bool VisitCXXOperatorCallExpr(CXXOperatorCallExpr* oc) override {
      if (const VarDecl* vd = wholeValueAssignment(oc)) {
        assigned.insert(vd);
        lhs.insert(cast<DeclRefExpr>(oc->getArg(0)->IgnoreParenImpCasts()));
      }
      return true;
    }
    bool VisitUnaryOperator(UnaryOperator* u) override {
      if (u->getOpcode() == UO_AddrOf)
        if (const auto* dr = dyn_cast<DeclRefExpr>(u->getSubExpr()->IgnoreParenImpCasts()))
          if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl())) aliased.insert(vd);
      return true;
    }
    bool VisitVarDecl(VarDecl* v) override {
      if (v->getType()->isReferenceType() && v->getInit() != nullptr)
        if (const auto* dr = dyn_cast<DeclRefExpr>(v->getInit()->IgnoreParenImpCasts()))
          if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl())) aliased.insert(vd);
      return true;
    }
    bool VisitLambdaExpr(LambdaExpr* l) override {
      for (const LambdaCapture& c : l->captures())
        if (c.capturesVariable() && c.getCaptureKind() == LCK_ByRef)
          if (const auto* vd = dyn_cast<VarDecl>(c.getCapturedVar())) aliased.insert(vd);
      return true;
    }
  } find;
  find.TraverseStmt(body->getBody());
  std::set<const VarDecl*, SrcLess> vars;
  for (const VarDecl* vd : find.assigned)
    if (!find.aliased.contains(vd)) vars.insert(vd);
  if (vars.empty()) return;
  // The variables of vars that st names other than as the left operand of
  // such an assignment.
  auto uses = [&](const Stmt* st) {
    struct Uses : DynamicRecursiveASTVisitor {
      Uses() { ShouldVisitImplicitCode = true; }
      const std::set<const VarDecl*, SrcLess>* vars = nullptr;
      const std::set<const DeclRefExpr*>* lhs = nullptr;
      std::set<const VarDecl*, SrcLess> found;
      bool VisitDeclRefExpr(DeclRefExpr* d) override {
        if (const auto* vd = dyn_cast<VarDecl>(d->getDecl()); vd && vars->contains(vd) && !lhs->contains(d))
          found.insert(vd);
        return true;
      }
    } u;
    u.vars = &vars;
    u.lhs = &find.lhs;
    u.TraverseStmt(const_cast<Stmt*>(st));
    return u.found;
  };
  std::map<const CFGBlock*, std::set<const VarDecl*, SrcLess>, SrcLess> liveIn;
  std::map<const Stmt*, std::set<const VarDecl*, SrcLess>> after;
  for (bool changed = true; changed;) {
    changed = false;
    for (const CFGBlock* b : *cfg) {
      std::set<const VarDecl*, SrcLess> live;
      for (const CFGBlock::AdjacentBlock& succ : b->succs())
        if (const CFGBlock* sb = succ.getReachableBlock())
          if (auto it = liveIn.find(sb); it != liveIn.end()) live.insert(it->second.begin(), it->second.end());
      for (auto e = b->rbegin(); e != b->rend(); ++e) {
        std::optional<CFGStmt> cs = e->getAs<CFGStmt>();
        if (!cs) continue;
        const Stmt* st = cs->getStmt();
        after[st] = live;
        if (const auto* ds = dyn_cast<DeclStmt>(st))
          for (const Decl* d : ds->decls())
            if (const auto* vd = dyn_cast<VarDecl>(d)) live.erase(vd);
        if (const VarDecl* vd = wholeValueAssignment(st); vd != nullptr && vars.contains(vd)) live.erase(vd);
        for (const VarDecl* vd : uses(st)) live.insert(vd);
      }
      std::set<const VarDecl*, SrcLess>& in = liveIn[b];
      if (in != live) {
        in = std::move(live);
        changed = true;
      }
    }
  }
  for (const auto& [st, live] : after) {
    std::set<const VarDecl*>& o = out[st];
    for (const VarDecl* vd : vars) {
      if (live.contains(vd))
        o.insert(vd);
      else
        o.erase(vd);
    }
  }
}

// STN-192: a local std::future's destructor waits for its task
// ([futures.async]/5), so the loans it holds for the task live to the end
// of its lifetime, used or not: it is live from its declaration to every
// end of its scope (CFGLifetimeEnds), as if read there.
void futuresLiveToTheirEnd(AnalysisDeclContext& ac, std::map<const Stmt*, std::set<const VarDecl*>>& out) {
  CFG* cfg = ac.getCFG();
  if (cfg == nullptr) return;
  auto future = [](const VarDecl* vd) {
    if (vd == nullptr || !vd->hasLocalStorage() || vd->getType()->isReferenceType()) return false;
    const CXXRecordDecl* rd = vd->getType()->getAsCXXRecordDecl();
    if (rd == nullptr) return false;
    std::string n = rd->getQualifiedNameAsString();
    if (n == "std::future" || pork::taskThreadRecord(rd)) return true;  // STN-206, STN-249
    // STN-210: a std::vector<std::jthread>, whose destructor joins them.
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd);
    if (n != "std::vector" || spec == nullptr || spec->getTemplateArgs().size() < 1 ||
        spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
      return false;
    const CXXRecordDecl* e = spec->getTemplateArgs()[0].getAsType()->getAsCXXRecordDecl();
    return e != nullptr && (e->getQualifiedNameAsString() == "std::jthread" ||
                            e->getQualifiedNameAsString() == "std::future");  // STN-192
  };
  bool any = false;
  for (const CFGBlock* b : *cfg)
    for (const CFGElement& e : *b)
      if (std::optional<CFGLifetimeEnds> le = e.getAs<CFGLifetimeEnds>(); le && future(le->getVarDecl())) any = true;
  if (!any) return;
  std::map<const CFGBlock*, std::set<const VarDecl*, SrcLess>, SrcLess> liveIn;
  for (bool changed = true; changed;) {
    changed = false;
    for (const CFGBlock* b : *cfg) {
      std::set<const VarDecl*, SrcLess> live;
      for (const CFGBlock::AdjacentBlock& succ : b->succs())
        if (const CFGBlock* sb = succ.getReachableBlock())
          if (auto it = liveIn.find(sb); it != liveIn.end()) live.insert(it->second.begin(), it->second.end());
      for (auto e = b->rbegin(); e != b->rend(); ++e) {
        if (std::optional<CFGLifetimeEnds> le = e->getAs<CFGLifetimeEnds>()) {
          if (future(le->getVarDecl())) live.insert(le->getVarDecl());
          continue;
        }
        std::optional<CFGStmt> cs = e->getAs<CFGStmt>();
        if (!cs) continue;
        const Stmt* st = cs->getStmt();
        out[st].insert(live.begin(), live.end());
        if (const auto* ds = dyn_cast<DeclStmt>(st))
          for (const Decl* d : ds->decls())
            if (const auto* vd = dyn_cast<VarDecl>(d)) live.erase(vd);
      }
      std::set<const VarDecl*, SrcLess>& in = liveIn[b];
      if (in != live) {
        in = std::move(live);
        changed = true;
      }
    }
  }
}

}  // namespace

const VarDecl* wholeValueAssignment(const Stmt* s) {
  const auto* oc = dyn_cast_or_null<CXXOperatorCallExpr>(s);
  if (oc == nullptr || oc->getOperator() != OO_Equal || oc->getNumArgs() != 2) return nullptr;
  const auto* md = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
  if (md == nullptr || !(md->isCopyAssignmentOperator() || md->isMoveAssignmentOperator()) ||
      !(md->isImplicit() || md->isDefaulted()) || !pork::library::systemDeclaration(*md->getParent()))
    return nullptr;
  const auto* dr = dyn_cast<DeclRefExpr>(oc->getArg(0)->IgnoreParenImpCasts());
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (vd == nullptr || !vd->hasLocalStorage() || isa<ParmVarDecl>(vd) || vd->getType()->isReferenceType())
    return nullptr;
  const CXXRecordDecl* rd = vd->getType()->getAsCXXRecordDecl();
  return rd != nullptr && rd->getCanonicalDecl() == md->getParent()->getCanonicalDecl() ? vd : nullptr;
}

// Live variables after each expression (the value after the statement). An
// assignment `p = ...` kills p (killAtAssign): the old value's loans are not
// used after it (`v.push_back(1); p = &cv[0]; return *p;`). Clang does not
// kill references (the assignment writes through them), and in a compound
// assignment the left-hand side is read. Loan-carrying classes are assigned
// with operator=, a call: clang kills nothing there, but the defaulted
// assignment of a standard class does (wholeValuesKilledAtAssign).
std::map<const Stmt*, std::set<const VarDecl*>> liveAfter(AnalysisDeclContext& ac) {
  std::map<const Stmt*, std::set<const VarDecl*>> out;
  std::unique_ptr<LiveVariables> lv = LiveVariables::computeLiveness(ac, true);
  if (lv == nullptr) return out;
  struct Collect : LiveVariables::Observer {
    std::map<const Stmt*, std::set<const VarDecl*>>& out;
    explicit Collect(std::map<const Stmt*, std::set<const VarDecl*>>& o) : out(o) {}
    void observeStmt(const Stmt* s, const CFGBlock*, const LiveVariables::LivenessValues& v) override {
      std::set<const VarDecl*>& live = out[s];
      for (const VarDecl* d : v.liveDecls) live.insert(d);
      // STN-84: a live binding keeps the hidden variable and its holder
      // live; they are what carry the loans (clang counts the binding).
      for (const BindingDecl* b : v.liveBindings) {
        if (const auto* dd = dyn_cast_or_null<VarDecl>(b->getDecomposedDecl())) live.insert(dd);
        if (const VarDecl* holding = b->getHoldingVar()) live.insert(holding);
      }
    }
  } collect(out);
  lv->runOnAllBlocks(collect);
  wholeValuesKilledAtAssign(ac, out);
  referencesWrittenThrough(ac, out);
  futuresLiveToTheirEnd(ac, out);
  if (ac.getCFG() != nullptr) addHandlerLiveness(*ac.getCFG(), out, true);  // STN-175
  return out;
}

}  // namespace pork::loancheck
