// Restrict summary exemptions to exchanges with an inert replacement.
#pragma once
#include "OwningField.hpp"

namespace pork::owning_detail {
inline bool literalExchange(const clang::Expr* e, bool length = false) {
  using namespace clang;
  const auto* call = dyn_cast<CallExpr>(skipParens(e));
  if (!call || call->getNumArgs() != 2 || !call->getDirectCallee() ||
      call->getDirectCallee()->getQualifiedNameAsString() != "std::exchange" ||
      !isa<DeclRefExpr>(call->getCallee()->IgnoreParenImpCasts())) return false;
  const Expr* arg = call->getArg(1);
  while (true) {
    arg = arg->IgnoreParens();
    if (const auto* t = dyn_cast<MaterializeTemporaryExpr>(arg)) arg = t->getSubExpr();
    else if (const auto* c = dyn_cast<ImplicitCastExpr>(arg)) {
      if (c->getCastKind() != CK_NoOp) return false;
      arg = c->getSubExpr();
    } else break;
  }
  if (!length) return isa<CXXNullPtrLiteralExpr>(arg);
  const auto* zero = dyn_cast<IntegerLiteral>(arg);
  return zero && zero->getValue().isZero();
}
}
