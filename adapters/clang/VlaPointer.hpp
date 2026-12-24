#pragma once

#include <clang/AST/Decl.h>
#include <clang/AST/Expr.h>

#include <optional>

namespace pork {

// The element type of the array type t, with t's own qualifiers: in C,
// `const unsigned char (*a)[n]` may put the const on the array type, and
// an array's qualifiers are its elements' (C11 6.7.3p9).
inline clang::QualType arrayElement(clang::QualType t, const clang::ArrayType& a) {
  clang::QualType e = a.getElementType().getCanonicalType();
  return e.withFastQualifiers(t.getCanonicalType().getLocalFastQualifiers() | t.getLocalFastQualifiers());
}

// STN-254: an implicit cast from a pointer to an array of T to a pointer to
// an array of variable length of T (`&a` given for `const T (*)[n]`), as
// const T or T. The lengths shall be equal (C11 6.7.6.2p6); Silver checks
// that at the call.
inline bool vlaPointerCast(const clang::CastExpr& c) {
  using namespace clang;
  if (isa<ExplicitCastExpr>(c) || c.getCastKind() != CK_BitCast) return false;
  QualType to = c.getType(), from = c.getSubExpr()->getType();
  if (!to->isPointerType() || !from->isPointerType()) return false;
  // Canonical array types carry their qualifiers on the elements.
  const ArrayType* t = to->getPointeeType().getCanonicalType()->getAsArrayTypeUnsafe();
  const ArrayType* f = from->getPointeeType().getCanonicalType()->getAsArrayTypeUnsafe();
  if (!isa_and_nonnull<VariableArrayType>(t) || f == nullptr || !(isa<ConstantArrayType>(f) || isa<VariableArrayType>(f)))
    return false;
  QualType te = arrayElement(to->getPointeeType(), *t), fe = arrayElement(from->getPointeeType(), *f);
  if (te.getUnqualifiedType() != fe.getUnqualifiedType() || te.isVolatileQualified() || fe.isVolatileQualified()) return false;
  return te.isConstQualified() || !fe.isConstQualified();
}

// STN-254: a parameter `const T (*a)[n]` whose length n is an earlier
// parameter of integer type: T (with its const) and n, else nullopt.
struct VlaParam {
  clang::QualType element;
  const clang::ParmVarDecl* length = nullptr;
};
inline std::optional<VlaParam> vlaParam(const clang::ParmVarDecl& p) {
  using namespace clang;
  QualType t = p.getType();
  if (!t->isPointerType()) return std::nullopt;
  const auto* a = dyn_cast_or_null<VariableArrayType>(t->getPointeeType().getCanonicalType()->getAsArrayTypeUnsafe());
  if (a == nullptr || a->getSizeExpr() == nullptr) return std::nullopt;
  const auto* dr = dyn_cast<DeclRefExpr>(a->getSizeExpr()->IgnoreParenImpCasts());
  const auto* n = dr != nullptr ? dyn_cast<ParmVarDecl>(dr->getDecl()) : nullptr;
  if (n == nullptr || !n->getType()->isIntegerType() || n->getType()->isBooleanType()) return std::nullopt;
  return VlaParam{arrayElement(t->getPointeeType(), *a), n};
}

// A pointer to an array of variable length (any form): its element type.
inline clang::QualType vlaPointee(clang::QualType t) {
  using namespace clang;
  if (t.isNull() || !t->isPointerType()) return {};
  const auto* a = dyn_cast_or_null<VariableArrayType>(t->getPointeeType().getCanonicalType()->getAsArrayTypeUnsafe());
  return a != nullptr ? arrayElement(t->getPointeeType(), *a) : QualType();
}

}  // namespace pork
