// Liveness for the loan model (LoanCheck): which variables are used after
// each statement, a write through a reference counted as a use.
#include "TaskThread.hpp"
#include "LoanLiveness.hpp"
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

// Clang räknar `r = 3` som en definition av r, inte en användning, också
// när r är en referens: då är tilldelningen en skrivning genom r, och lånet r
// bär måste leva till den (`int& r = v[0]; v.push_back(1); r = 3;`). För
// referensvariabler som tilldelas räknas här varje förekomst som en
// användning (bakåt över CFG:n, död vid deklarationen).
void referencesWrittenThrough(AnalysisDeclContext& ac, std::map<const Stmt*, std::set<const VarDecl*>>& out) {
  CFG* cfg = ac.getCFG();
  const Decl* body = ac.getDecl();
  if (cfg == nullptr || body == nullptr || body->getBody() == nullptr) return;
  // Variabeln som bär lånen för en förekomst: referensvariabeln själv, eller
  // för en bindning i `auto& [a, b] = e` den dolda referensvariabeln.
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

// Levande variabler efter varje uttryck (värdet efter satsen). En
// tilldelning `p = ...` dödar p (killAtAssign): det gamla värdets lån
// används inte efter den (`v.push_back(1); p = &cv[0]; return *p;`).
// Clang dödar inte referenser (tilldelningen skriver genom dem), och i en
// sammansatt tilldelning läses vänsterledet. Lånebärande klasser tilldelas
// med operator=, ett anrop: där dödas inget.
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
      // STN-84: en levande bindning håller den dolda variabeln och sin
      // hållare levande; det är de som bär lånen (clang räknar bindningen).
      for (const BindingDecl* b : v.liveBindings) {
        if (const auto* dd = dyn_cast_or_null<VarDecl>(b->getDecomposedDecl())) live.insert(dd);
        if (const VarDecl* holding = b->getHoldingVar()) live.insert(holding);
      }
    }
  } collect(out);
  lv->runOnAllBlocks(collect);
  referencesWrittenThrough(ac, out);
  futuresLiveToTheirEnd(ac, out);
  if (ac.getCFG() != nullptr) addHandlerLiveness(*ac.getCFG(), out, true);  // STN-175
  return out;
}

}  // namespace pork::loancheck
