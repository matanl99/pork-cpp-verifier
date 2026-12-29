#pragma once

#include <clang/AST/ExprCXX.h>

namespace pork::localcheck {

// STN-39, STN-170. At a direct text sink only, the literal lives forever
// and offset one still designates at least the final zero. Check the
// promoted operand normally, including any calls and side effects.
inline const clang::Expr* literalSuffixOffset(const clang::Expr* arg) {
  using namespace clang;
  const auto* add = dyn_cast<BinaryOperator>(arg->IgnoreParens());
  if (!add || add->getOpcode() != BO_Add) return nullptr;
  const auto* decay = dyn_cast<ImplicitCastExpr>(add->getLHS()->IgnoreParens());
  if (!decay || decay->getCastKind() != CK_ArrayToPointerDecay) return nullptr;
  const auto* lit = dyn_cast<StringLiteral>(decay->getSubExpr()->IgnoreParens());
  if (!lit || !lit->isOrdinary() || lit->getLength() == 0) return nullptr;
  const auto* promotion = dyn_cast<ImplicitCastExpr>(add->getRHS()->IgnoreParens());
  if (!promotion || promotion->getCastKind() != CK_IntegralCast) return nullptr;
  const Expr* offset = promotion->getSubExpr()->IgnoreParens();
  if (!offset->getType()->isBooleanType()) return nullptr;
  if (const auto* cast = dyn_cast<CastExpr>(offset))
    if (cast->getCastKind() != CK_LValueToRValue) return nullptr;
  return promotion;
}

}  // namespace pork::localcheck
