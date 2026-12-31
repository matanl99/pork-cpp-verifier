#pragma once
// SLV-249, BRZ-2: the one try block the flow follows: it handles the
// declared exit (PORK_THROWS_IF) of a call that is its first statement.
// The handlers then see the state as it was before the call, because
// nothing before the call in the block writes and the callee takes
// scalars by value. Whether they run is decided by what decides that the
// callee throws.

#include "LocalCheck.hpp"

#include <clang/AST/Decl.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/StmtCXX.h>

namespace pork {

namespace handled_exit_detail {

// A function whose body declares an exit.
inline bool declaresExit(const clang::FunctionDecl& f) {
  const clang::FunctionDecl* def = nullptr;
  if (!f.hasBody(def) || def == nullptr) return false;
  const auto* body = llvm::dyn_cast_or_null<clang::CompoundStmt>(def->getBody());
  if (body == nullptr) return false;
  for (const clang::Stmt* s : body->body())
    if (exceptionalExit(s)) return true;
  return false;
}

// Code that may throw: a call, a construction, new, delete, a throw, a
// lambda or a nested try.
inline bool mayThrow(const clang::Stmt* s) {
  if (s == nullptr) return false;
  if (llvm::isa<clang::CallExpr, clang::CXXConstructExpr, clang::CXXNewExpr, clang::CXXDeleteExpr,
                clang::CXXThrowExpr, clang::CXXTryStmt, clang::LambdaExpr>(s))
    return true;
  for (const clang::Stmt* c : s->children())
    if (mayThrow(c)) return true;
  return false;
}

// Code that may throw or write: also an assignment or an increment.
inline bool mayThrowOrWrite(const clang::Stmt* s) {
  if (s == nullptr) return false;
  if (mayThrow(s)) return true;
  if (const auto* b = llvm::dyn_cast<clang::BinaryOperator>(s); b != nullptr && b->isAssignmentOp()) return true;
  if (const auto* u = llvm::dyn_cast<clang::UnaryOperator>(s); u != nullptr && u->isIncrementDecrementOp())
    return true;
  for (const clang::Stmt* c : s->children())
    if (mayThrowOrWrite(c)) return true;
  return false;
}

inline const clang::CallExpr* callOf(const clang::Expr* e) {
  if (e == nullptr) return nullptr;
  e = e->IgnoreImplicit()->IgnoreParens();
  if (const auto* fe = llvm::dyn_cast<clang::FullExpr>(e)) e = fe->getSubExpr()->IgnoreImplicit()->IgnoreParens();
  const auto* c = llvm::dyn_cast<clang::CallExpr>(e);
  return c != nullptr && !llvm::isa<clang::CXXMemberCallExpr, clang::CXXOperatorCallExpr>(c) ? c : nullptr;
}

}  // namespace handled_exit_detail

// The call whose declared exit the try block handles, or null when the
// try block is not of the form:
//   try { f(args); ... } catch (...) { ... }
// where the first statement is a call of a free function that declares an
// exit or that this unit does not define (as a statement, a return or the
// initializer of one scalar variable), its parameters are scalars by
// value, its arguments call nothing and write nothing, the rest of the
// block calls, constructs and throws nothing (it may write: the handlers
// do not see it), and no handler names its exception object.
inline const clang::CallExpr* handledExitCall(const clang::CXXTryStmt& t) {
  using namespace handled_exit_detail;
  const clang::CompoundStmt* block = t.getTryBlock();
  if (block == nullptr || block->body_empty()) return nullptr;
  const clang::Stmt* first = block->body_front();
  const clang::CallExpr* call = nullptr;
  if (const auto* e = llvm::dyn_cast<clang::Expr>(first)) call = callOf(e);
  else if (const auto* r = llvm::dyn_cast<clang::ReturnStmt>(first)) call = callOf(r->getRetValue());
  else if (const auto* d = llvm::dyn_cast<clang::DeclStmt>(first); d != nullptr && d->isSingleDecl())
    if (const auto* v = llvm::dyn_cast<clang::VarDecl>(d->getSingleDecl());
        v != nullptr && v->getType()->isScalarType())
      call = callOf(v->getInit());
  if (call == nullptr) return nullptr;
  const clang::FunctionDecl* callee = call->getDirectCallee();
  // A callee this unit does not define (another unit, a receipt) is taken
  // on its form alone: its flow summary, or what it reads when that is
  // unknown, decides whether it throws (SLV-249).
  if (callee == nullptr || llvm::isa<clang::CXXMethodDecl>(callee) ||
      (callee->isDefined() ? !declaresExit(*callee) : callee->isVariadic()))
    return nullptr;
  for (const clang::ParmVarDecl* p : callee->parameters())
    if (p->getType()->isReferenceType() || !p->getType()->isScalarType() || p->getType()->isPointerType())
      return nullptr;
  for (const clang::Expr* a : call->arguments())
    if (mayThrowOrWrite(a)) return nullptr;
  // What follows the call runs only when it returns: it may write, but
  // nothing else in the block may throw to the handlers.
  for (auto it = std::next(block->body_begin()); it != block->body_end(); ++it)
    if (mayThrow(*it)) return nullptr;
  for (unsigned i = 0; i < t.getNumHandlers(); ++i)
    if (const clang::VarDecl* v = t.getHandler(i)->getExceptionDecl(); v != nullptr && v->isReferenced())
      return nullptr;
  return call;
}

}  // namespace pork
