// Internal helpers shared by algorithm dispatch and searches.
#pragma once

#include "Translator.hpp"
#include "ArrayPositions.hpp"

namespace pork::ctranslate {

namespace {

// A Silver model restriction in addition to the partition checks for
// binary search. Check only operands in the interval, after evaluation.
// Defer the limit until after checking the entire partition. PORK_LIMIT
// assumes its condition, so an early limit could hide an actual error.
struct SearchOrder {
  std::string setup, update, limit;
};

SearchOrder searchOrder(const std::string& n, QualType et, const std::string& e, QualType vt, const std::string& v) {
  std::string ok;
  if (et->isRealFloatingType()) ok = e + " == " + e;
  if (vt->isRealFloatingType()) {
    if (!ok.empty()) ok += " && ";
    ok += v + " == " + v;
  }
  if (ok.empty()) return {};
  const std::string valid = v + "_ordered";
  return {"_Bool " + valid + " = 1; ", valid + " &= (" + ok + "); ",
          "PORK_LIMIT(" + valid + ", " + quoted(n + " with NaN in search operands") + "); "};
}

// SLV-202: elements a sort can order: scalars, or with a projection the
// class that has the key field (of arithmetic or enum type, STN-261).
bool projectable(QualType et, const FieldDecl* key) {
  if (key == nullptr) return et->isIntegralOrEnumerationType() || et->isRealFloatingType();
  const auto* rd = et->getAsCXXRecordDecl();
  return rd != nullptr && key->getParent()->getCanonicalDecl() == rd->getCanonicalDecl() &&
         (key->getType()->isIntegralOrEnumerationType() || key->getType()->isRealFloatingType());
}

// `&P::k` (STN-261): the field k, else nullptr.
const FieldDecl* projectedField(const Expr* e) {
  for (;;) {
    e = e->IgnoreParenImpCasts();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else break;
  }
  const auto* u = dyn_cast<UnaryOperator>(e);
  if (u == nullptr || u->getOpcode() != UO_AddrOf || !u->getType()->isMemberDataPointerType()) return nullptr;
  const auto* dr = dyn_cast<DeclRefExpr>(u->getSubExpr()->IgnoreParens());
  const auto* f = dr != nullptr ? dyn_cast<FieldDecl>(dr->getDecl()) : nullptr;
  return f != nullptr && !f->isBitField() ? f : nullptr;
}

// N of a std::array<T, N> or of a C array T[N] (the type of a range
// argument, behind a reference), else none.
std::optional<std::uint64_t> fixedArrayLength(QualType t) {
  t = t.getNonReferenceType().getCanonicalType();
  if (const auto* a = dyn_cast<ConstantArrayType>(t.getTypePtr())) return a->getSize().getZExtValue();
  return array_positions::stdArrayLength(t->getAsCXXRecordDecl());
}

// T of a std::array<T, N> (fixedArrayLength holds).
QualType stdArrayElement(QualType t) {
  const auto* spec = array_positions::stdArrayClass(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  return spec->getTemplateArgs()[0].getAsType();
}

}  // namespace

}  // namespace pork::ctranslate
