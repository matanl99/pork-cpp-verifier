// Local thread lifetimes. Project the structured control flow onto one
// non-escaping thread at a time. Argument loans stay in LoanChecker.
#include "ThreadFlow.hpp"
#include "TaskThread.hpp"

#include <clang/AST/ExprCXX.h>
#include <clang/AST/ParentMapContext.h>
#include <clang/AST/StmtCXX.h>
#include <algorithm>
#include <set>
#include <vector>

namespace pork {
namespace {
using namespace clang;

const CompoundStmt* scope(const VarDecl& v, const DeclStmt*& decl) {
  auto& ctx = v.getASTContext();
  auto ds = ctx.getParents(v);
  decl = ds.size() == 1 ? ds[0].get<DeclStmt>() : nullptr;
  if (!decl || !decl->isSingleDecl()) return nullptr;
  auto cs = ctx.getParents(*decl);
  return cs.size() == 1 ? cs[0].get<CompoundStmt>() : nullptr;
}

const DeclRefExpr* member(const Stmt* s, const VarDecl& v, llvm::StringRef name) {
  const auto* call = dyn_cast_or_null<CXXMemberCallExpr>(s);
  if (!call || call->getNumArgs() || !call->getMethodDecl() ||
      call->getMethodDecl()->getNameAsString() != name) return nullptr;
  const auto* d = dyn_cast<DeclRefExpr>(call->getImplicitObjectArgument()->IgnoreParenImpCasts());
  return d && d->getDecl() == &v ? d : nullptr;
}

// Only built-in scalar operations. In particular, implicit construction,
// overloaded operators, conversions by user code and cleanups are excluded.
bool scalar(const Stmt* s) {
  if (!s || isa<NullStmt>(s)) return true;
  if (const auto* ds = dyn_cast<DeclStmt>(s)) {
    if (!ds->isSingleDecl()) return false;
    const auto* v = dyn_cast<VarDecl>(ds->getSingleDecl());
    return v && v->hasLocalStorage() && !v->hasAttrs() && v->getType()->isArithmeticType() &&
           scalar(v->getInit());
  }
  const auto* e = dyn_cast<Expr>(s);
  if (!e || !e->getType()->isArithmeticType() ||
      !isa<DeclRefExpr, IntegerLiteral, FloatingLiteral, CharacterLiteral, CXXBoolLiteralExpr,
           ParenExpr, ImplicitCastExpr, UnaryOperator, BinaryOperator>(e)) return false;
  for (const auto* child : s->children())
    if (!scalar(child)) return false;
  return true;
}

bool closed(const Stmt* s, const VarDecl& v, const std::set<const DeclRefExpr*>& allowed) {
  if (!s) return true;
  if (const auto* d = dyn_cast<DeclRefExpr>(s); d && d->getDecl() == &v) return allowed.contains(d);
  if (const auto* l = dyn_cast<LambdaExpr>(s))
    for (const auto& c : l->captures())
      if (c.capturesVariable() && c.getCapturedVar() == &v) return false;
  for (const auto* child : s->children())
    if (!closed(child, v, allowed)) return false;
  return true;
}

// The declaration splits the block. Before successful construction there
// is no obligation. Normal destruction and exceptional escape are distinct
// sinks. A union at a merge must never turn a possible second join into a
// definite first join.
struct Graph {
  enum State : unsigned { live = 1, joined = 2 };
  enum Kind { exit, branch, query, join, unsupported };
  struct Node {
    Kind kind;
    unsigned next, other, seen = 0;
  };
  static constexpr unsigned normal = 0, exceptional = 1;
  std::vector<Node> nodes{{exit, 0, 0}, {exit, 0, 0}};
  const VarDecl& thread;
  std::set<const DeclRefExpr*> allowed;
  // A break or continue aimed outside the declaring block destroys v.
  unsigned breakTo = normal, continueTo = normal;

  explicit Graph(const VarDecl& v) : thread(v) {}

  unsigned add(Kind kind, unsigned next, unsigned other = exceptional) {
    nodes.push_back({kind, next, other});
    return nodes.size() - 1;
  }

  // Build edges backwards from each statement's continuation. A handler
  // is usable only inside the declaring scope and only if it catches all.
  unsigned build(const Stmt* s, unsigned next, unsigned handler) {
    if (!s) return next;
    if (const auto* block = dyn_cast<CompoundStmt>(s)) {
      for (auto it = block->body_end(); it != block->body_begin();)
        next = build(*--it, next, handler);
      return next;
    }
    if (auto* d = member(s, thread, "join")) {
      allowed.insert(d);
      return add(join, next, handler);
    }
    if (const auto* test = dyn_cast<IfStmt>(s)) {
      if (test->getInit() || test->getConditionVariable() || test->isConsteval() || test->isConstexpr())
        return add(unsupported, next, handler);
      const auto* cond = test->getCond()->IgnoreParenImpCasts();
      unsigned yes = build(test->getThen(), next, handler);
      unsigned no = build(test->getElse(), next, handler);
      if (const auto* u = dyn_cast<UnaryOperator>(cond); u && u->getOpcode() == UO_LNot) {
        cond = u->getSubExpr()->IgnoreParenImpCasts();
        std::swap(yes, no);
      }
      if (auto* d = member(cond, thread, "joinable")) {
        allowed.insert(d);
        return add(query, yes, no);
      }
      if (scalar(test->getCond())) return add(branch, yes, no);
      return add(unsupported, add(branch, yes, no), handler);
    }
    if (const auto* loop = dyn_cast<WhileStmt>(s)) {
      if (loop->getConditionVariable() || !scalar(loop->getCond())) return add(unsupported, next, handler);
      unsigned head = add(branch, next, next);
      const auto outerBreak = breakTo, outerContinue = continueTo;
      breakTo = next;
      continueTo = head;
      unsigned body = build(loop->getBody(), head, handler);
      nodes[head].next = body;
      breakTo = outerBreak;
      continueTo = outerContinue;
      return head;
    }
    if (const auto* t = dyn_cast<CXXTryStmt>(s); t && t->getNumHandlers() == 1 &&
        !t->getHandler(0)->getExceptionDecl()) {
      unsigned caught = build(t->getHandler(0)->getHandlerBlock(), next, handler);
      return build(t->getTryBlock(), next, caught);
    }
    if (const auto* ret = dyn_cast<ReturnStmt>(s))
      return scalar(ret->getRetValue()) ? normal : add(branch, normal, handler);
    if (isa<BreakStmt>(s)) return breakTo;
    if (isa<ContinueStmt>(s)) return continueTo;
    if (isa<CXXThrowExpr>(s)) return handler;
    if (scalar(s)) return next;
    // A direct call may unwind even when its arguments are plain values.
    if (const auto* call = dyn_cast<CallExpr>(s); call && call->getDirectCallee() &&
        !isa<CXXMethodDecl>(call->getDirectCallee())) {
      for (auto* arg : call->arguments())
        if (!scalar(arg)) return add(unsupported, next, handler);
      const auto* type = call->getDirectCallee()->getType()->getAs<FunctionProtoType>();
      return type && !type->hasDependentExceptionSpec() && type->isNothrow() ? next : add(branch, next, handler);
    }
    // A second start can fail before the second thread exists. Its own
    // proof covers the successful start and every use of that thread.
    if (const auto* ds = dyn_cast<DeclStmt>(s); ds && ds->isSingleDecl())
      if (const auto* v = dyn_cast<VarDecl>(ds->getSingleDecl()); v && v->hasLocalStorage() &&
          plainThreadRecord(v->getType()->getAsCXXRecordDecl())) return add(branch, next, handler);
    if (const auto* call = dyn_cast<CXXMemberCallExpr>(s))
      if (const auto* d = dyn_cast<DeclRefExpr>(call->getImplicitObjectArgument()->IgnoreParenImpCasts()))
        if (const auto* v = dyn_cast<VarDecl>(d->getDecl()); v && v != &thread &&
            plainThreadRecord(v->getType()->getAsCXXRecordDecl()) && member(s, *v, "join"))
          return add(branch, next, handler);
    return add(unsupported, next, handler);
  }

  bool prove(unsigned entry) {
    std::vector<std::pair<unsigned, unsigned>> pending{{entry, live}};
    while (!pending.empty()) {
      auto [id, state] = pending.back();
      pending.pop_back();
      auto& node = nodes[id];
      state &= ~node.seen;
      if (!state) continue;
      node.seen |= state;
      switch (node.kind) {
        case exit:
          if (state & live) return false;
          continue;
        case unsupported:
          if (state & live) return false;
          pending.emplace_back(node.other, state);
          break;
        case branch:
          pending.emplace_back(node.other, state);
          break;
        case query:
          pending.emplace_back(node.other, state & joined);
          state &= live;
          break;
        case join:
          if (state != live) return false;
          // The existing valid-join assumption applies at the boundary.
          // A local handler cannot treat a throwing join as successful.
          if (node.other != exceptional) pending.emplace_back(node.other, live);
          state = joined;
          break;
      }
      pending.emplace_back(node.next, state);
    }
    return true;
  }
};
}  // namespace

bool immediateThreadJoin(const VarDecl& v) {
  const DeclStmt* decl;
  const auto* block = scope(v, decl);
  if (!block) return false;
  auto it = std::find(block->body_begin(), block->body_end(), decl);
  if (it == block->body_end() || ++it == block->body_end()) return false;
  auto* only = member(*it, v, "join");
  return only && closed(block, v, {only});
}

bool proveThreadJoin(const VarDecl& v, const FunctionDecl& owner) {
  const DeclStmt* decl;
  const auto* block = scope(v, decl);
  if (!block) return false;
  Graph graph(v);
  unsigned next = Graph::normal;
  for (auto it = block->body_end(); it != block->body_begin();) {
    const auto* s = *--it;
    if (s == decl)
      return closed(owner.getBody(), v, graph.allowed) && graph.prove(next);
    next = graph.build(s, next, Graph::exceptional);
  }
  return false;
}

bool extendedJoinLoop(const CXXForRangeStmt& loop) {
  const auto* body = dyn_cast<CompoundStmt>(loop.getBody());
  const auto* t = loop.getLoopVariable();
  if (!body || body->size() < 2 || !t || loop.getInit() || !stdThreadRecord(
        t->getType().getNonReferenceType()->getAsCXXRecordDecl(), "std::jthread")) return false;
  bool found = false;
  for (auto* s : body->body()) {
    if (member(s, *t, "join")) {
      if (found) return false;
      found = true;
    } else if (!scalar(s)) return false;
  }
  return found;
}
}  // namespace pork
