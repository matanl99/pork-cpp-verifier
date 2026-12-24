// STN-73 fixes the identity of a mutable reference to the receiver.
#pragma once
#include <clang/AST/ExprCXX.h>

namespace pork {
inline const clang::ParmVarDecl* postIdentityOperand(const clang::BinaryOperator& b) {
  using namespace clang;
  if (!b.isEqualityOp()) return nullptr;
  const auto* lhs = b.getLHS()->IgnoreParenImpCasts();
  const auto* rhs = b.getRHS()->IgnoreParenImpCasts();
  if (isa<CXXThisExpr>(rhs)) std::swap(lhs, rhs);
  const auto* addr = dyn_cast<UnaryOperator>(rhs);
  if (!isa<CXXThisExpr>(lhs) || !addr || addr->getOpcode() != UO_AddrOf) return nullptr;
  const auto* d = dyn_cast<DeclRefExpr>(addr->getSubExpr()->IgnoreParens());
  return d ? dyn_cast<ParmVarDecl>(d->getDecl()) : nullptr;
}
}
