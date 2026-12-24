// Closed induction variables and interval proofs for STN-187 and STN-191.
#include "ArrayPositions.hpp"
#include "MainArgs.hpp"

#include <clang/Analysis/CFG.h>
#include <algorithm>
#include <limits>
#include <map>

namespace pork {
namespace {

using Bound = std::int64_t;

std::optional<Bound> number(const Expr* e, ASTContext& ctx) {
  if (!e || e->isValueDependent() || !e->getType()->isIntegerType()) return {};
  auto n = e->getIntegerConstantExpr(ctx);
  if (!n || n->isNegative() || n->getActiveBits() > 31) return {};
  return n->getZExtValue();
}

const DeclRefExpr* reference(const Expr* e, const VarDecl* var) {
  if (!e) return nullptr;
  const auto* d = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  return d && d->getDecl() == var ? d : nullptr;
}

std::optional<Bound> stepOf(const Expr* inc, const VarDecl* var, ASTContext& ctx) {
  if (!inc) return {};
  if (const auto* u = dyn_cast<UnaryOperator>(inc)) {
    if (u->isIncrementDecrementOp() && reference(u->getSubExpr(), var))
      return u->isIncrementOp() ? 1 : -1;
  }
  if (const auto* b = dyn_cast<CompoundAssignOperator>(inc)) {
    auto n = number(b->getRHS(), ctx);
    if (!n || !*n || !reference(b->getLHS(), var)) return {};
    if (b->getOpcode() == BO_AddAssign) return *n;
    if (b->getOpcode() == BO_SubAssign) return -*n;
  }
  return {};
}

// A lower bound on argc and the variables known to lie in [0, argc).
// Widen a loop index to this whole interval on its true edge. This
// makes joins finite even for an unknown number of arguments.
struct Bounds {
  Bound least = 0;
  std::set<const VarDecl*> indices;

  bool merge(const Bounds& other) {
    auto before = indices.size();
    std::erase_if(indices, [&](auto* v) { return !other.indices.contains(v); });
    bool changed = before != indices.size() || other.least < least;
    least = std::min(least, other.least);
    return changed;
  }
};

struct ArgumentUses : DynamicRecursiveASTVisitor {
  const ParmVarDecl* argc;
  const ParmVarDecl* argv;
  ASTContext& ctx;
  std::set<const DeclRefExpr*>& allowed;
  // A comparison of argc with a constant (argc first), wherever it is a
  // branch (if, while, &&, ||, ?:); its edges refine the least argc.
  std::map<const Expr*, std::pair<BinaryOperatorKind, Bound>> guards;
  std::map<const ForStmt*, const VarDecl*> loops;
  std::map<const ArraySubscriptExpr*, const DeclRefExpr*> reads;
  std::set<const DeclRefExpr*> indexUses;
  std::vector<const DeclRefExpr*> refs;

  ArgumentUses(const FunctionDecl& fd, std::set<const DeclRefExpr*>& allowed)
      : argc(fd.getParamDecl(0)), argv(fd.getParamDecl(1)), ctx(fd.getASTContext()), allowed(allowed) {
    ShouldVisitImplicitCode = true;
    ShouldVisitLambdaBody = true;
  }

  bool VisitLambdaExpr(LambdaExpr* lambda) override {
    for (const auto& capture : lambda->captures())
      if (capture.capturesVariable() &&
          (capture.getCapturedVar() == argc || capture.getCapturedVar() == argv))
        return false;
    return true;
  }

  bool VisitBinaryOperator(BinaryOperator* b) override {
    if (!b->isComparisonOp()) return true;
    const auto* d = count(b->getLHS());
    auto n = number(d ? b->getRHS() : b->getLHS(), ctx);
    auto op = b->getOpcode();
    if (!d) {
      d = count(b->getRHS());
      op = BinaryOperator::reverseComparisonOp(op);
    }
    if (!n || !d) return true;
    guards[b] = {op, *n};
    allowed.insert(d);
    return true;
  }

  // argc, also through a cast to an integer type at least as wide as int:
  // argc >= 0, so the value is kept (`static_cast<unsigned>(argc) > 2u`).
  const DeclRefExpr* count(const Expr* e) const {
    for (;;) {
      e = e->IgnoreParenImpCasts();
      const auto* c = dyn_cast<ExplicitCastExpr>(e);
      if (c == nullptr) break;
      QualType to = c->getType();
      if (!to->isIntegerType() || to->isBooleanType() || to->isEnumeralType() ||
          ctx.getIntWidth(to) < ctx.getIntWidth(ctx.IntTy) ||
          (c->getCastKind() != CK_IntegralCast && c->getCastKind() != CK_NoOp))
        return nullptr;
      e = c->getSubExpr();
    }
    return reference(e, argc);
  }

  bool VisitForStmt(ForStmt* f) override {
    const auto* decl = dyn_cast_or_null<DeclStmt>(f->getInit());
    if (!decl || !decl->isSingleDecl()) return true;
    const auto* v = dyn_cast<VarDecl>(decl->getSingleDecl());
    const auto* b = dyn_cast_or_null<BinaryOperator>(f->getCond());
    if (!v || !v->hasLocalStorage() || !ctx.hasSameType(v->getType(), ctx.IntTy) ||
        !number(v->getInit(), ctx) || !b || !b->isComparisonOp() || stepOf(f->getInc(), v, ctx) != 1)
      return true;
    bool left = reference(b->getLHS(), v);
    auto op = left ? b->getOpcode() : BinaryOperator::reverseComparisonOp(b->getOpcode());
    auto* count = reference(left ? b->getRHS() : b->getLHS(), argc);
    auto* index = reference(left ? b->getLHS() : b->getRHS(), v);
    if (!count || !index || (op != BO_LT && op != BO_NE)) return true;
    loops.emplace(f, v);
    allowed.insert(count);
    indexUses.insert(index);
    const auto* u = dyn_cast<UnaryOperator>(f->getInc());
    indexUses.insert(reference(u ? u->getSubExpr() : cast<BinaryOperator>(f->getInc())->getLHS(), v));
    return true;
  }

  bool VisitArraySubscriptExpr(ArraySubscriptExpr* a) override {
    if (auto* d = reference(a->getBase(), argv)) reads.emplace(a, d);
    return true;
  }

  bool VisitDeclRefExpr(DeclRefExpr* d) override {
    refs.push_back(d);
    return true;
  }
};

}  // namespace

bool intervalArgv(const FunctionDecl& fd, const CompoundStmt& body, ArgvReads& out,
                  std::set<const DeclRefExpr*>& allowed) {
  ArgumentUses uses(fd, allowed);
  if (!uses.TraverseStmt(const_cast<CompoundStmt*>(&body))) return false;
  if (uses.reads.empty()) return false;
  CFG::BuildOptions options;
  options.PruneTriviallyFalseEdges = false;
  options.AddEHEdges = true;
  options.setAlwaysAdd(Stmt::ArraySubscriptExprClass);
  auto graph = CFG::buildCFG(&fd, const_cast<CompoundStmt*>(&body), &uses.ctx, options);
  if (!graph) return false;
  std::map<const CFGBlock*, Bounds> entry;
  // The state on each edge, for a block that branches on the value of an
  // || or && whose operands were evaluated in blocks before it.
  std::map<std::pair<const CFGBlock*, const CFGBlock*>, Bounds> edges;
  // The value of `c` (an || or &&) on the edge from `p`: known when p ends
  // with the short-circuit test of c or of an operand on its left with the
  // same operator (true for ||, false for &&), and the edge is the one that
  // skips the rest.
  auto shortCircuit = [](const CFGBlock& p, const CFGBlock& to, const BinaryOperator& c) -> std::optional<bool> {
    const auto* t = dyn_cast_or_null<BinaryOperator>(p.getTerminatorStmt());
    if (t == nullptr || t->getOpcode() != c.getOpcode() || p.succ_size() != 2) return std::nullopt;
    for (const Expr* x = &c;;) {
      if (x == t) break;
      const auto* b = dyn_cast<BinaryOperator>(x->IgnoreParens());
      if (b == nullptr || b->getOpcode() != c.getOpcode()) return std::nullopt;
      x = b->getLHS()->IgnoreParens();
    }
    bool orOp = c.getOpcode() == BO_LOr;
    const CFGBlock* skip = *(orOp ? p.succ_begin() : p.succ_begin() + 1);
    if (skip != &to) return std::nullopt;
    return orOp;
  };
  std::vector<const CFGBlock*> todo{&graph->getEntry()};
  entry.emplace(todo.front(), Bounds{});
  while (!todo.empty()) {
    const auto* block = todo.back();
    todo.pop_back();
    const auto* test = block->getTerminatorStmt();
    // A branch on an || or && computed before: each arm gets the states of
    // the edges on which the value may be what the arm needs.
    std::optional<Bounds> armState[2];
    const auto* logical = block->succ_size() == 2 && block->getLastCondition() != nullptr
                              ? dyn_cast<BinaryOperator>(block->getLastCondition()->IgnoreParenImpCasts())
                              : nullptr;
    if (logical != nullptr && !logical->isLogicalOp()) logical = nullptr;
    if (logical != nullptr)
      for (const auto& pred : block->preds()) {
        const CFGBlock* p = pred.getReachableBlock();
        auto e = p != nullptr ? edges.find({p, block}) : edges.end();
        if (e == edges.end()) continue;
        std::optional<bool> value = shortCircuit(*p, *block, *logical);
        for (int k = 0; k < 2; ++k)
          if (!value || *value == (k == 0)) {
            if (!armState[k]) armState[k] = e->second;
            else armState[k]->merge(e->second);
          }
      }
    unsigned arm = 0;
    for (const auto& successor : block->succs()) {
      bool yes = arm++ == 0;
      const auto* next = successor.getReachableBlock();
      if (!next) continue;
      if (logical != nullptr && !armState[yes ? 0 : 1]) continue;  // no path gives that value
      Bounds state = logical != nullptr ? *armState[yes ? 0 : 1] : entry.at(block);
      if (const Expr* c = block->succ_size() == 2 ? block->getLastCondition() : nullptr) {
        // `!` swaps the edges.
        bool holds = yes;
        for (c = c->IgnoreParenImpCasts();;) {
          const auto* u = dyn_cast<UnaryOperator>(c);
          if (u == nullptr || u->getOpcode() != UO_LNot) break;
          holds = !holds;
          c = u->getSubExpr()->IgnoreParenImpCasts();
        }
        if (auto g = uses.guards.find(c); g != uses.guards.end()) {
          auto [op, n] = g->second;
          if (!holds) op = BinaryOperator::negateComparisonOp(op);
          // argc op n holds on this edge.
          if (op == BO_GE || op == BO_EQ) state.least = std::max(state.least, n);
          if (op == BO_GT) state.least = std::max(state.least, n + 1);
          // argc != n with argc >= n known: argc >= n + 1.
          if (op == BO_NE && state.least == n) state.least = n + 1;
        }
      }
      if (const auto* f = dyn_cast_or_null<ForStmt>(test); f && uses.loops.contains(f)) {
        auto* v = uses.loops.at(f);
        state.indices.erase(v);
        // A unit step from i < argc cannot overflow int, even at INT_MAX.
        if (cast<BinaryOperator>(f->getCond())->getOpcode() == BO_NE &&
            *number(v->getInit(), uses.ctx) > state.least) return false;
        if (yes) state.indices.insert(v);
      }
      // Queue next again when its entry or this edge changed: a branch on
      // an || or && reads the edges one by one.
      auto [e, freshEdge] = edges.try_emplace({block, next}, state);
      bool edgeChanged = freshEdge || e->second.merge(state);
      auto [it, fresh] = entry.try_emplace(next, state);
      bool entryChanged = fresh || it->second.merge(state);
      if (entryChanged || edgeChanged) todo.push_back(next);
    }
  }
  for (const auto& [block, state] : entry)
    for (auto element : *block) {
      auto stmt = element.getAs<CFGStmt>();
      if (!stmt) continue;
      auto* a = dyn_cast<ArraySubscriptExpr>(stmt->getStmt());
      if (!a || !uses.reads.contains(a)) continue;
      if (!argvTextCopied(*a, uses.ctx)) return false;
      if (auto k = number(a->getIdx(), uses.ctx)) {
        if (*k >= state.least) return false;
      } else {
        const auto* v = array_positions::localRef(a->getIdx());
        if (!v || !state.indices.contains(v)) return false;
        uses.indexUses.insert(reference(a->getIdx(), v));
      }
      out.reads.insert(a);
      allowed.insert(uses.reads.at(a));
    }
  for (const auto& [f, v] : uses.loops)
    for (const auto* d : uses.refs)
      if (d->getDecl() == v && !uses.indexUses.contains(d)) return false;
  return out.reads.size() == uses.reads.size();
}

}  // namespace pork

namespace pork::array_positions {
namespace {

// Widen the back edge to the entire reachable progression. Intersect
// with the guard before checking the last read and its successor.
// Bound arithmetic is independent of the number of loop iterations.
bool safeProgression(Bound start, Bound stop, Bound size, BinaryOperatorKind op, Bound step) {
  if (step < 0) {
    // Reflect the cursor. The original one-past position is unreadable.
    if (start == size) return false;
    start = size - start;
    stop = size - stop;
    op = BinaryOperator::reverseComparisonOp(op);
    step = -step;
  }
  if (op == BO_NE) {
    if (step != 1 || start > stop) return false;
    op = BO_LT;
  }
  if (op != BO_LT && op != BO_LE) return false;
  Bound high = stop - (op == BO_LT);
  if (start > high) return true;
  Bound last = start + (high - start) / step * step;
  return last < size && step <= size - last;
}

std::optional<Position> cursor(const VarDecl* p, const ForStmt& loop, ASTContext& ctx) {
  if (!p || !p->hasLocalStorage() || !p->getType()->isPointerType() || !p->getInit()) return {};
  auto start = position(p->getInit(), ctx);
  if (!start || p->getType()->getPointeeType().getCanonicalType().getUnqualifiedType() != start->element)
    return {};
  OnlyReadThrough uses(p, ctx);
  uses.ShouldVisitLambdaBody = true;
  uses.TraverseStmt(const_cast<Stmt*>(loop.getBody()));
  if (!uses.ok) return {};
  return start;
}

}  // namespace

std::optional<Loop> intervalLoop(const ForStmt& f, ASTContext& ctx) {
  auto* ds = dyn_cast_or_null<DeclStmt>(f.getInit());
  auto* cond = dyn_cast_or_null<BinaryOperator>(f.getCond());
  if (!ds || !cond || !cond->isComparisonOp() || !f.getInc()) return {};
  auto it = ds->decl_begin();
  if (it == ds->decl_end()) return {};
  const auto* p = dyn_cast<VarDecl>(*it++);
  auto start = cursor(p, f, ctx);
  if (!start) return {};
  bool left = localRef(cond->getLHS()) == p;
  if (!left && localRef(cond->getRHS()) != p) return {};
  auto op = left ? cond->getOpcode() : BinaryOperator::reverseComparisonOp(cond->getOpcode());
  const Expr* limit = left ? cond->getRHS() : cond->getLHS();
  if (it != ds->decl_end()) {
    // On the true edge 0 <= p < q < N. The updates may cross,
    // but neither can leave [0,N] and both are readable in the body.
    const auto* q = dyn_cast<VarDecl>(*it++);
    if (it != ds->decl_end() || !q || localRef(limit) != q || op != BO_LT) return {};
    auto end = cursor(q, f, ctx);
    auto* inc = dyn_cast<BinaryOperator>(f.getInc());
    if (!end || start->sized || end->key != start->key || end->at >= end->n ||
        !inc || inc->getOpcode() != BO_Comma || stepOf(inc->getLHS(), p, ctx) != 1 ||
        stepOf(inc->getRHS(), q, ctx) != -1) return {};
    start->steps.push_back(inc->getLHS());
    start->steps.push_back(inc->getRHS());
    return Loop{p, std::move(*start), std::move(*end)};
  }
  auto end = position(limit, ctx);
  auto step = stepOf(f.getInc(), p, ctx);
  if (!end || start->key != end->key || !step || start->n != end->n || start->sized != end->sized) return {};
  if (start->sized) {
    // Symbolic endpoints stand for zero and size, never numeric offsets.
    if (*step != 1 || (op != BO_NE && op != BO_LT) || start->at > end->at) return {};
  } else if (start->n > std::numeric_limits<Bound>::max() ||
             !safeProgression(start->at, end->at, start->n, op, *step)) return {};
  return Loop{p, std::move(*start), std::move(*end)};
}

}  // namespace pork::array_positions
