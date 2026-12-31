// STN-191: range endpoints and the reach of standard algorithms.
#include "Checker.hpp"
#include "ArrayPositions.hpp"
#include "LibraryOrigin.hpp"

#include <clang/AST/DynamicRecursiveASTVisitor.h>
#include <clang/Analysis/AnalysisDeclContext.h>
#include <clang/Analysis/CFG.h>
#include <clang/Lex/Lexer.h>
#include <limits>

using namespace clang;

namespace pork::localcheck {

// STN-191, [iterator.requirements.general]: a range [first, last) given to
// std is valid only when last is reachable from first. Two positions in one
// array whose length the type gives, with first after last, make the call
// undefined whatever the elements are (`std::find(std::end(a),
// std::begin(a), x)`). With a run-time length (`c.data() + c.size()`,
// `c.data()`) the call is undefined only for a non-empty container: a
// question of values, Silver's.
namespace {
// A local pointer variable whose every use in its function reads its value
// (no assignment, step, address, reference or capture that writes): its
// value is its initialiser's wherever it is read.
const Expr* readOnlyInit(const Expr* e, ASTContext& ctx) {
  const auto* dr = dyn_cast<DeclRefExpr>(e);
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (vd == nullptr || isa<ParmVarDecl>(vd) || !vd->hasLocalStorage() || !vd->getType()->isPointerType() ||
      vd->getInit() == nullptr)
    return nullptr;
  const auto* fn = dyn_cast_or_null<FunctionDecl>(vd->getParentFunctionOrMethod());
  if (fn == nullptr || !fn->hasBody()) return nullptr;
  struct Uses : DynamicRecursiveASTVisitor {
    const VarDecl* v;
    std::vector<const DeclRefExpr*> found;
    explicit Uses(const VarDecl* v) : v(v) { ShouldVisitLambdaBody = true; }
    bool VisitDeclRefExpr(DeclRefExpr* d) override {
      if (d->getDecl() == v) found.push_back(d);
      return true;
    }
  } uses(vd);
  uses.TraverseStmt(const_cast<Stmt*>(fn->getBody()));
  for (const DeclRefExpr* d : uses.found) {
    DynTypedNodeList up = ctx.getParentMapContext().getParents(*d);
    const auto* read = up.empty() ? nullptr : up[0].get<ImplicitCastExpr>();
    if (read == nullptr || read->getCastKind() != CK_LValueToRValue) return nullptr;
  }
  return vd->getInit();
}

// A local pointer variable that the function writes only by assignment
// statements `v = x;` standing directly in a block (not in a lambda, a
// condition or a larger expression), and otherwise only reads, in a
// function without goto: the values that may reach a read `e`. In
// straight-line code that is the last such assignment, or the declaration,
// before it. Where more than one may reach (a statement before the read that
// assigns v deeper down, `if (c) v = x;`, a loop around the read that
// assigns v, a read in a switch body), the definitions that reach the read
// in the function's CFG (reachingInCfg). A try around the read that assigns
// v gives none, as an uninitialised declaration does.
std::vector<const Expr*> reachingInCfg(const DeclRefExpr& read, const VarDecl& vd, const FunctionDecl& fn,
                                       const std::vector<const BinaryOperator*>& assignments);

std::vector<const Expr*> reachingAssignment(const Expr* e, ASTContext& ctx) {
  const auto* dr = dyn_cast<DeclRefExpr>(e);
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (vd == nullptr || isa<ParmVarDecl>(vd) || !vd->hasLocalStorage() || !vd->getType()->isPointerType())
    return {};
  const auto* fn = dyn_cast_or_null<FunctionDecl>(vd->getParentFunctionOrMethod());
  if (fn == nullptr || !fn->hasBody()) return {};
  struct Uses : DynamicRecursiveASTVisitor {
    const VarDecl* v;
    std::vector<const DeclRefExpr*> found;
    bool jumps = false;
    explicit Uses(const VarDecl* v) : v(v) { ShouldVisitLambdaBody = true; }
    bool VisitDeclRefExpr(DeclRefExpr* d) override {
      if (d->getDecl() == v) found.push_back(d);
      return true;
    }
    bool VisitGotoStmt(GotoStmt*) override { return !(jumps = true); }
    bool VisitIndirectGotoStmt(IndirectGotoStmt*) override { return !(jumps = true); }
  } uses(vd);
  uses.TraverseStmt(const_cast<Stmt*>(fn->getBody()));
  if (uses.jumps) return {};
  ParentMapContext& parents = ctx.getParentMapContext();
  auto parentOf = [&](const DynTypedNode& n) -> std::optional<DynTypedNode> {
    DynTypedNodeList up = parents.getParents(n);
    if (up.empty()) return std::nullopt;
    return up[0];
  };
  // Every ancestor up to the body, none of them a lambda.
  auto inBody = [&](const Stmt* s) {
    for (std::optional<DynTypedNode> n = DynTypedNode::create(*s); n; n = parentOf(*n)) {
      if (n->get<LambdaExpr>() != nullptr) return false;
      if (n->get<Stmt>() == fn->getBody()) return true;
    }
    return false;
  };
  // An assignment statement as it stands in its block: `v = x;`, or with
  // the temporaries of x (`v = std::find(v, e, 1);`, the 1 bound to a
  // const T&) in an ExprWithCleanups around it.
  auto statement = [](const Stmt* s) -> const BinaryOperator* {
    if (const auto* w = dyn_cast_or_null<ExprWithCleanups>(s)) s = w->getSubExpr();
    return dyn_cast_or_null<BinaryOperator>(s);
  };
  std::vector<const BinaryOperator*> assignments;
  for (const DeclRefExpr* d : uses.found) {
    std::optional<DynTypedNode> up = parentOf(DynTypedNode::create(*d));
    // `return v;` reads v as an xvalue (the implicit move, [class.copy.elision]):
    // a NoOp cast before the read.
    if (const auto* x = up ? up->get<ImplicitCastExpr>() : nullptr; x != nullptr && x->getCastKind() == CK_NoOp)
      up = parentOf(*up);
    if (!up) return {};
    if (const auto* read = up->get<ImplicitCastExpr>(); read != nullptr && read->getCastKind() == CK_LValueToRValue)
      continue;
    const auto* a = up->get<BinaryOperator>();
    if (a == nullptr || a->getOpcode() != BO_Assign || a->getLHS()->IgnoreParens() != d) return {};
    // The statement `v = x;` (with its temporaries) and where it stands: in
    // a block, or as the whole body of an if, else, loop or case label.
    const Stmt* stmt = a;
    std::optional<DynTypedNode> block = parentOf(*up);
    if (block && block->get<ExprWithCleanups>() != nullptr) {
      stmt = block->get<ExprWithCleanups>();
      block = parentOf(*block);
    }
    const Stmt* holder = block ? block->get<Stmt>() : nullptr;
    bool body = false;
    if (holder == nullptr) body = false;
    else if (isa<CompoundStmt>(holder)) body = true;
    else if (const auto* i = dyn_cast<IfStmt>(holder)) body = i->getThen() == stmt || i->getElse() == stmt;
    else if (const auto* f = dyn_cast<ForStmt>(holder)) body = f->getBody() == stmt;
    else if (const auto* w = dyn_cast<WhileStmt>(holder)) body = w->getBody() == stmt;
    else if (const auto* d = dyn_cast<DoStmt>(holder)) body = d->getBody() == stmt;
    else if (const auto* r = dyn_cast<CXXForRangeStmt>(holder)) body = r->getBody() == stmt;
    else if (const auto* c = dyn_cast<SwitchCase>(holder)) body = c->getSubStmt() == stmt;
    if (!body || !inBody(a)) return {};
    assignments.push_back(a);
  }
  if (assignments.empty() || !inBody(e)) return {};
  auto holdsAssignment = [&](const Stmt* outer) {
    for (const BinaryOperator* a : assignments)
      for (std::optional<DynTypedNode> n = DynTypedNode::create(*a); n; n = parentOf(*n)) {
        if (n->get<Stmt>() == outer) return true;
        if (n->get<Stmt>() == fn->getBody()) break;
      }
    return false;
  };
  const Stmt* node = e;
  while (node != fn->getBody()) {
    std::optional<DynTypedNode> up = parentOf(DynTypedNode::create(*node));
    // A read in an initialiser (`long n = std::count(lo, hi, 1);`): on
    // from the variable to its declaration statement.
    while (up && up->get<Stmt>() == nullptr && up->get<VarDecl>() != nullptr) up = parentOf(*up);
    const Stmt* p = up ? up->get<Stmt>() : nullptr;
    if (p == nullptr) return {};
    if (isa<SwitchStmt, SwitchCase, LabelStmt>(p)) return reachingInCfg(*dr, *vd, *fn, assignments);
    if (const auto* block = dyn_cast<CompoundStmt>(p)) {
      const Stmt* const* at = std::find(block->body_begin(), block->body_end(), node);
      while (at != block->body_begin()) {
        const Stmt* before = *--at;
        if (const BinaryOperator* a = statement(before);
            a != nullptr && std::find(assignments.begin(), assignments.end(), a) != assignments.end())
          return {a->getRHS()};
        if (const auto* ds = dyn_cast<DeclStmt>(before))
          for (const Decl* d : ds->decls())
            if (d == vd) return vd->getInit() != nullptr ? std::vector<const Expr*>{vd->getInit()} : std::vector<const Expr*>{};
        if (holdsAssignment(before)) return reachingInCfg(*dr, *vd, *fn, assignments);
      }
    } else if (isa<CXXTryStmt>(p) && holdsAssignment(p)) {
      return {};
    } else if (isa<ForStmt, WhileStmt, DoStmt, CXXForRangeStmt>(p) && holdsAssignment(p)) {
      return reachingInCfg(*dr, *vd, *fn, assignments);
    }
    node = p;
  }
  return {};
}

// Reaching definitions of vd over fn's CFG, for one read: the declaration
// (definition 0) and the assignment statements (1..n) are the only writes
// (reachingAssignment checked that). A definition reaches the read when a
// path from it to the read assigns vd nowhere else. The values: the
// initialiser and the right-hand sides; none when the uninitialised
// declaration reaches, the read is not in the CFG, or a try holds an
// assignment (its exception edges).
std::vector<const Expr*> reachingInCfg(const DeclRefExpr& read, const VarDecl& vd, const FunctionDecl& fn,
                                       const std::vector<const BinaryOperator*>& assignments) {
  struct Tries : DynamicRecursiveASTVisitor {
    bool any = false;
    bool VisitCXXTryStmt(CXXTryStmt*) override { return !(any = true); }
  } tries;
  tries.TraverseStmt(const_cast<Stmt*>(fn.getBody()));
  if (tries.any) return {};
  AnalysisDeclContextManager mgr(fn.getASTContext());
  mgr.getCFGBuildOptions().setAllAlwaysAdd();
  AnalysisDeclContext* ac = mgr.getContext(&fn);
  const CFG* cfg = ac != nullptr ? ac->getCFG() : nullptr;
  if (cfg == nullptr) return {};
  auto definition = [&](const Stmt* s) -> int {
    if (const auto* ds = dyn_cast<DeclStmt>(s))
      for (const Decl* d : ds->decls())
        if (d == &vd) return 0;
    for (std::size_t i = 0; i < assignments.size(); ++i)
      if (s == assignments[i]) return static_cast<int>(i) + 1;
    return -1;
  };
  using Defs = std::set<int>;
  std::vector<Defs> out(cfg->getNumBlockIDs());
  auto in = [&](const CFGBlock& b) {
    Defs d;
    for (const CFGBlock::AdjacentBlock& p : b.preds())
      if (const CFGBlock* pb = p.getReachableBlock()) d.insert(out[pb->getBlockID()].begin(), out[pb->getBlockID()].end());
    return d;
  };
  for (bool changed = true; changed;) {
    changed = false;
    for (const CFGBlock* b : *cfg) {
      Defs cur = in(*b);
      for (const CFGElement& el : *b)
        if (auto cs = el.getAs<CFGStmt>())
          if (int d = definition(cs->getStmt()); d >= 0) cur = {d};
      if (cur != out[b->getBlockID()]) {
        out[b->getBlockID()] = std::move(cur);
        changed = true;
      }
    }
  }
  Defs reaching;
  bool found = false;
  for (const CFGBlock* b : *cfg) {
    Defs cur = in(*b);
    for (const CFGElement& el : *b)
      if (auto cs = el.getAs<CFGStmt>()) {
        if (cs->getStmt() == &read) {
          found = true;
          reaching.insert(cur.begin(), cur.end());
        }
        if (int d = definition(cs->getStmt()); d >= 0) cur = {d};
      }
  }
  if (!found) return {};
  std::vector<const Expr*> values;
  for (int d : reaching) {
    const Expr* v = d == 0 ? vd.getInit() : assignments[static_cast<std::size_t>(d) - 1]->getRHS();
    if (v == nullptr) return {};
    values.push_back(v);
  }
  return values;
}

// The positions a bound of the range check below may have:
// array_positions::position, and the spellings that need no permission
// there: the address of `a[k]` (also `m[1][k]`) or of `*p` (`&*(a + 3)`),
// std::next/std::prev of a position with a constant count (1 without one),
// a local pointer that is only read (readOnlyInit, followed through any
// number of copies) or whose value at the read is that of one assignment
// before it (reachingAssignment), and each arm of `c ? x : y`, on its own. A spelling
// outside these, or a position outside [0, N], gives none for that path;
// the others still count. Each position found is one the bound may have,
// so when the budget of nodes or positions runs out, those found so far
// are kept: a reversed pair among them is still a reason. A walk that runs
// out of nodes may have missed one, so the range is not accepted either
// The cap of 64 positions drops positions too, but only past 64 distinct
// ones of the bound, all of which are checked.
using Positions = std::vector<array_positions::Position>;
struct Bound {
  Positions positions;
  bool chosen = false;     // a conditional chooses at run time
  bool exhausted = false;  // the walk stopped on its node budget: positions may be missing
};

class BoundWalk {
 public:
  explicit BoundWalk(ASTContext& ctx) : ctx_(ctx) {}
  Bound of(const Expr* e) {
    Bound b;
    walk(e, b);
    b.exhausted = b.exhausted || nodes_ > rangeBoundNodes;
    return b;
  }

 private:
  // A position past rangeBoundPositions is not kept: the bound is then
  // exhausted, as past the node budget, so a reversed pair among the
  // dropped ones is not missed (unknown is rejected).
  static void add(Bound& b, const array_positions::Position& p) {
    for (const auto& q : b.positions)
      if (q.key == p.key && q.at == p.at && q.length == p.length) return;
    if (b.positions.size() >= rangeBoundPositions) {
      b.exhausted = true;
      return;
    }
    b.positions.push_back(p);
  }
  static void moved(const Bound& from, std::int64_t k, Bound& out) {
    out.chosen = out.chosen || from.chosen;
    out.exhausted = out.exhausted || from.exhausted;
    for (array_positions::Position p : from.positions) {
      if (!p.length) continue;
      std::int64_t at = static_cast<std::int64_t>(p.at) + k;
      if (at < 0 || static_cast<std::uint64_t>(at) > *p.length) continue;
      p.at = static_cast<std::uint64_t>(at);
      add(out, p);
    }
  }
  static void merge(const Bound& from, Bound& out) {
    out.chosen = out.chosen || from.chosen;
    out.exhausted = out.exhausted || from.exhausted;
    for (const auto& p : from.positions) add(out, p);
  }

  void walk(const Expr* e, Bound& out) {
    if (++nodes_ > rangeBoundNodes) return;
    e = e->IgnoreParenImpCasts();
    // `const int* e = std::end(a); ... std::find(e, b, x)` (STN-191): the
    // initialiser's positions, computed once however often it is reached.
    if (const Expr* init = readOnlyInit(e, ctx_)) {
      if (auto m = memo_.find(init); m != memo_.end()) return merge(m->second, out);
      // `const int* p = p;` reads itself: no position.
      if (!following_.insert(init).second) return;
      Bound b;
      walk(init, b);
      following_.erase(init);
      memo_.emplace(init, b);
      return merge(b, out);
    }
    // `lo = &a[3]; hi = &a[1]; std::count(lo, hi, 1)` (STN-191): the values
    // of the assignments (or the declaration) that may reach the read; more
    // than one (`if (c) lo = &a[3];`, a loop) is a choice at run time.
    if (std::vector<const Expr*> values = reachingAssignment(e, ctx_); !values.empty()) {
      if (values.size() > 1) out.chosen = true;
      for (const Expr* value : values) {
        if (auto m = memo_.find(value); m != memo_.end()) {
          merge(m->second, out);
          continue;
        }
        if (!following_.insert(value).second) continue;
        Bound b;
        walk(value, b);
        following_.erase(value);
        memo_.emplace(value, b);
        merge(b, out);
      }
      return;
    }
    // `c ? &a[3] : &a[0]`: either arm may be the bound.
    if (const auto* c = dyn_cast<AbstractConditionalOperator>(e)) {
      out.chosen = true;
      walk(c->getTrueExpr(), out);
      walk(c->getFalseExpr(), out);
      return;
    }
    if (const Expr* operand = array_positions::addressOperand(e)) {
      if (const auto* s = dyn_cast<ArraySubscriptExpr>(operand)) {
        if (auto k = array_positions::constant(s->getIdx(), ctx_))
          if (auto p = array_positions::position(s->getBase(), ctx_)) moved(Bound{{*p}}, *k, out);
        return;
      }
      if (const auto* d = dyn_cast<UnaryOperator>(operand); d != nullptr && d->getOpcode() == UO_Deref)
        return walk(d->getSubExpr(), out);
    }
    if (auto step = library::iteratorStep(e)) {  // std::next/prev, std::ranges::next/prev
      std::optional<std::int64_t> k = 1;
      if (step->count != nullptr) k = array_positions::constant(step->count, ctx_);
      if (!k || *k == std::numeric_limits<std::int64_t>::min()) return;
      Bound from;
      walk(step->base, from);
      return moved(from, step->next ? *k : -*k, out);
    }
    if (auto p = array_positions::stdArrayPosition(e, ctx_)) return add(out, *p);
    // `a.begin() + 3`, `std::end(a) - 1` on a std::array: a constant step of
    // a position above (array_positions::position knows the built-in forms).
    if (const auto* b = dyn_cast<BinaryOperator>(e);
        b != nullptr && (b->getOpcode() == BO_Add || b->getOpcode() == BO_Sub) && b->getType()->isPointerType()) {
      bool left = b->getLHS()->getType()->isPointerType();
      if (left || b->getOpcode() == BO_Add)
        if (auto k = array_positions::constant(left ? b->getRHS() : b->getLHS(), ctx_);
            k && *k != std::numeric_limits<std::int64_t>::min())
          if (auto p = array_positions::stdArrayPosition((left ? b->getLHS() : b->getRHS())->IgnoreParenImpCasts(), ctx_))
            return moved(Bound{{*p}}, b->getOpcode() == BO_Sub ? -*k : *k, out);
    }
    if (auto p = array_positions::position(e, ctx_)) add(out, *p);
  }

  ASTContext& ctx_;
  std::size_t nodes_ = 0;
  std::set<const Expr*> following_;
  std::map<const Expr*, Bound> memo_;
};
}  // namespace

Reason Checker::reversedRange(const CallParts& c) const {
  const FunctionDecl& callee = *c.callee;
  // A std::ranges algorithm is a call of its function object
  // (`std::ranges::find(first, last, x)`); other operators are not ranges.
  if (!inSystemHeader(callee) || !library::loanNamespace(callee) ||
      (isa_and_nonnull<CXXOperatorCallExpr>(c.call) && localcheck::niebloidName(callee).empty()))
    return std::nullopt;
  ASTContext& ctx = const_cast<ASTContext&>(types_.context());
  for (unsigned i = 0; i < c.args.size(); ++i)
    for (unsigned j = i + 1; j < c.args.size(); ++j) {
      if (!c.args[i]->getType()->isPointerType() || !c.args[j]->getType()->isPointerType() ||
          !types_.libraryInterval(callee, i, j))
        continue;
      // Each pair of positions the bounds may have: a reversed one is a run
      // of the call that is undefined (`c ? &a[3] : &a[0], &a[1]`).
      Bound firsts = BoundWalk(ctx).of(c.args[i]);
      Bound lasts = BoundWalk(ctx).of(c.args[j]);
      const array_positions::Position* first = nullptr;
      const array_positions::Position* last = nullptr;
      for (const auto& f : firsts.positions)
        for (const auto& l : lasts.positions)
          // midpoint needs two positions in one array but permits a
          // negative distance. Keep the distinct-base check below.
          if (first == nullptr && f.key == l.key && f.length && l.length && f.at > l.at &&
              trustName(callee) != "std::midpoint") {
            first = &f;
            last = &l;
          }
      // Two std::array bases of one object (`m.A3::begin(), m.A4::end()`):
      // two arrays, so last is not reachable from first whatever the order.
      if (first == nullptr)
        for (const auto& f : firsts.positions)
          for (const auto& l : lasts.positions)
            if (!f.whole.empty() && f.whole == l.whole && f.key != l.key) {
              std::string object = "the object";
              if (f.array != nullptr) {
                llvm::StringRef text = Lexer::getSourceText(CharSourceRange::getTokenRange(f.array->getSourceRange()),
                                                            ctx.getSourceManager(), ctx.getLangOpts());
                if (!text.empty() && !f.array->getBeginLoc().isMacroID()) object = "'" + text.str() + "'";
              }
              return "calls " + trustName(callee) + " with a range from one std::array base of " + object +
                     " to another: they are two arrays, so the end is not reached from the start (STN-191, "
                     "[iterator.requirements.general])";
            }
      if (first == nullptr) {
        // Unknown is rejected: positions the walk did not reach may be
        // reversed ones.
        if (firsts.exhausted || lasts.exhausted)
          return "calls " + trustName(callee) +
                 " with a range whose bounds have more positions than Stone follows, so it cannot check "
                 "that the end is reached from the start (STN-191, [iterator.requirements.general])";
        continue;
      }
      const bool chosen = firsts.chosen || lasts.chosen;
      std::string array = "a";
      if (first->array != nullptr) {
        llvm::StringRef text = Lexer::getSourceText(CharSourceRange::getTokenRange(first->array->getSourceRange()),
                                                    ctx.getSourceManager(), ctx.getLangOpts());
        if (!text.empty() && !first->array->getBeginLoc().isMacroID()) array = text.str();
      }
      return "calls " + trustName(callee) + " with a range of '" + array + "' " + (chosen ? "that may run " : "") +
             "from element " +
             std::to_string(first->at) + " to element " + std::to_string(last->at) +
             ": the end lies before the start, so it is not reached from it (STN-191, "
             "[iterator.requirements.general]; the whole array is std::begin(" + array + "), std::end(" + array + "))";
    }
  return std::nullopt;
}

// STN-191: how far a std algorithm reaches from a pointer argument, by its
// rule in std.txt (reach, reachBack, reachCount, reachOne): as far as a
// range given with it ([alg.copy] copy's result), as a count
// ([alg.fill] fill_n), or one position ([alg.swap] iter_swap). Where the
// pointer is a position Stone knows in an array whose length its type gives
// (a std::array's iterator or data(), std::begin of a built-in array) and
// the reach is a constant, a reach past the array's end makes the call
// undefined whatever the elements are. A position or a reach known only at
// run time is Silver's question, as a variable step is (STN-39).
Reason Checker::pointerReach(const CallParts& c) const {
  const FunctionDecl& callee = *c.callee;
  if (!inSystemHeader(callee) || !library::loanNamespace(callee) ||
      (isa<CXXMethodDecl>(callee) && localcheck::niebloidName(callee).empty()))
    return std::nullopt;
  const LoanRule rule = types_.libraryRuleOf(callee);
  if (rule.reach.empty() && rule.reachBack.empty() && rule.reachCount.empty() && rule.reachOne.empty() &&
      rule.reachSum.empty() && rule.reachMin.empty())
    return std::nullopt;
  ASTContext& ctx = const_cast<ASTContext&>(types_.context());
  auto arg = [&](unsigned i) -> const Expr* { return i < c.args.size() ? c.args[i] : nullptr; };
  // A built-in array's decay that the forms of STN-191 do not permit is
  // rejected where it stands, with its own reason.
  auto decayRejected = [&](const Expr* e) {
    for (;;) {
      e = e->IgnoreParens();
      if (const auto* ic = dyn_cast<ImplicitCastExpr>(e)) {
        if (ic->getCastKind() == CK_ArrayToPointerDecay) return !positions_.decays.contains(ic);
        e = ic->getSubExpr();
      } else if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->isAdditiveOp()) {
        e = b->getLHS()->getType()->isPointerType() ? b->getLHS() : b->getRHS();
      } else {
        return false;
      }
    }
  };
  if (const auto* call = dyn_cast_or_null<CallExpr>(c.call))
    for (const Expr* e : call->arguments())
      if (e->getType()->isPointerType() && decayRejected(e)) return std::nullopt;
  // The positions of a pointer argument in arrays of a known length; none
  // when one of them is not known.
  auto fixed = [&](const Expr* e) {
    std::vector<array_positions::Position> out;
    if (e == nullptr || !e->getType()->isPointerType()) return out;
    Bound b = BoundWalk(ctx).of(e);
    if (b.positions.empty())
      if (auto p = array_positions::position(e, ctx)) b.positions.push_back(*p);
    if (b.exhausted) return out;
    for (const auto& p : b.positions) {
      if (!p.length) return std::vector<array_positions::Position>{};
      out.push_back(p);
    }
    return out;
  };
  // The most positions two pointers span: both at known positions of one
  // array, the end not before the start.
  auto between = [&](const Expr* first, const Expr* last) -> std::optional<std::uint64_t> {
    auto firsts = fixed(first);
    auto lasts = fixed(last);
    if (firsts.empty() || lasts.empty()) return std::nullopt;
    std::uint64_t most = 0;
    for (const auto& f : firsts)
      for (const auto& l : lasts) {
        if (f.key != l.key || f.at > l.at) return std::nullopt;
        most = std::max(most, l.at - f.at);
      }
    return most;
  };
  // A range argument that is a view of an array: a std::span of static
  // extent ([views.span]: N elements), or a std::span or
  // std::ranges::subrange built here from a whole array of a length in its
  // type, from two known positions of one array, or (a span) from a
  // pointer and a constant count ([span.cons], [range.subrange.ctor]).
  auto viewLength = [&](const Expr* e, const CXXRecordDecl* rd) -> std::optional<std::uint64_t> {
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd);
    if (spec == nullptr) return std::nullopt;
    const std::string name = spec->getSpecializedTemplate()->getQualifiedNameAsString();
    if (name != "std::span" && name != "std::ranges::subrange") return std::nullopt;
    const auto& targs = spec->getTemplateArgs();
    if (name == "std::span" && targs.size() >= 2 && targs[1].getKind() == TemplateArgument::Integral &&
        !targs[1].getAsIntegral().isMaxValue())
      return targs[1].getAsIntegral().getZExtValue();
    // The object built in the argument itself, through the temporary and
    // a functional cast (`std::ranges::subrange(f, l)`, `std::span<int>(a)`).
    for (;;) {
      e = e->IgnoreImplicit()->IgnoreParens();
      if (const auto* fc = dyn_cast<CXXFunctionalCastExpr>(e)) e = fc->getSubExpr();
      else break;
    }
    const auto* ce = dyn_cast<CXXConstructExpr>(e);
    if (ce == nullptr || ce->getConstructor()->isCopyOrMoveConstructor()) return std::nullopt;
    // (first, last): both of either view ([span.cons], [range.subrange.ctor]).
    if (ce->getNumArgs() == 2 && ce->getArg(0)->getType()->isPointerType() &&
        ce->getArg(1)->getType()->isPointerType())
      return between(ce->getArg(0), ce->getArg(1));
    // std::span(first, count) with a constant count: count elements.
    if (name == "std::span" && ce->getNumArgs() == 2 && ce->getArg(0)->getType()->isPointerType() &&
        ce->getArg(1)->getType()->isIntegerType()) {
      Expr::EvalResult r;
      const Expr* size = ce->getArg(1);
      if (size->isValueDependent() || !size->EvaluateAsInt(r, ctx) || r.Val.getInt().isNegative() ||
          r.Val.getInt().getActiveBits() > 63)
        return std::nullopt;
      return r.Val.getInt().getZExtValue();
    }
    // Either view of a whole array whose length is in its type.
    if (ce->getNumArgs() == 1) {
      QualType from = ce->getArg(0)->IgnoreImplicit()->getType().getNonReferenceType();
      if (const auto* at = ctx.getAsConstantArrayType(from)) return at->getSize().getZExtValue();
      if (const CXXRecordDecl* fr = from->getAsCXXRecordDecl()) return array_positions::stdArrayLength(fr);
    }
    return std::nullopt;
  };
  // The most positions a range reaches: the range from arg i at
  // known positions of one array, or a range argument of an array type.
  auto rangeLength = [&](unsigned i) -> std::optional<std::uint64_t> {
    const Expr* e = arg(i);
    if (e == nullptr) return std::nullopt;
    QualType t = e->getType().getNonReferenceType();
    if (const auto* at = ctx.getAsConstantArrayType(t)) return at->getSize().getZExtValue();
    if (const CXXRecordDecl* rd = t->getAsCXXRecordDecl()) {
      if (auto n = array_positions::stdArrayLength(rd)) return n;
      if (auto n = viewLength(e, rd)) return n;
    }
    // the longest range i starts: rotate_copy's [first, last), not
    // [first, middle)
    std::optional<unsigned> end;
    for (const auto& [x, y] : rule.intervals)
      if (x == i && (!end || y > *end)) end = y;
    if (!end) return std::nullopt;
    return between(e, arg(*end));
  };
  auto count = [&](unsigned n) -> std::optional<std::uint64_t> {
    const Expr* e = arg(n);
    Expr::EvalResult r;
    if (e == nullptr || e->isValueDependent() || !e->EvaluateAsInt(r, ctx)) return std::nullopt;
    if (r.Val.getInt().isNegative()) return 0;  // [alg.fill]: n <= 0 does nothing
    if (r.Val.getInt().getActiveBits() > 63) return std::nullopt;
    return r.Val.getInt().getZExtValue();
  };
  auto text = [&](const Expr* e) {
    llvm::StringRef s = Lexer::getSourceText(CharSourceRange::getTokenRange(e->getSourceRange()),
                                             ctx.getSourceManager(), ctx.getLangOpts());
    return s.empty() || e->getBeginLoc().isMacroID() ? std::string("a pointer") : "'" + s.str() + "'";
  };
  auto past = [&](unsigned k, std::uint64_t reach, bool back) -> Reason {
    for (const auto& p : fixed(arg(k))) {
      const std::uint64_t room = back ? p.at : *p.length - p.at;
      if (reach <= room) continue;
      return "calls " + trustName(callee) + " so that it may reach " + std::to_string(reach) + " position" +
             (reach == 1 ? "" : "s") + (back ? " back" : "") + " from " + text(arg(k)) + ", which has " +
             std::to_string(room) + " element" + (room == 1 ? "" : "s") + (back ? " before it" : " from it on") +
             " in its array of " + std::to_string(*p.length) + ": past the array (STN-191)";
    }
    return std::nullopt;
  };
  for (const auto& [k, i] : rule.reach)
    if (auto n = rangeLength(i))
      if (auto r = past(k, *n, false)) return r;
  for (const auto& [k, i] : rule.reachBack)
    if (auto n = rangeLength(i))
      if (auto r = past(k, *n, true)) return r;
  for (const auto& [k, n] : rule.reachCount)
    if (auto m = count(n))
      if (auto r = past(k, *m, false)) return r;
  for (unsigned k : rule.reachOne)
    if (auto r = past(k, 1, false)) return r;
  // reachAtMost (copy_if, remove_copy(_if), unique_copy): how many elements
  // are written depends on their values, so a destination shorter than the
  // range is Silver's question, as a run-time position is. Nothing here.
  // [alg.merge] merge writes both ranges, the set operations at most that
  // ([alg.set.operations]); set_intersection and the two-range
  // std::ranges::transform at most the shorter one ([alg.transform]).
  for (const auto& t : rule.reachSum)
    if (auto a = rangeLength(t.i))
      if (auto b = rangeLength(t.j))
        if (auto r = past(t.k, *a + *b, false)) return r;
  for (const auto& t : rule.reachMin)
    if (auto a = rangeLength(t.i))
      if (auto b = rangeLength(t.j))
        if (auto r = past(t.k, std::min(*a, *b), false)) return r;
  return std::nullopt;
}

}  // namespace pork::localcheck
