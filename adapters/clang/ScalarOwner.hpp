// Closed STN-106 protocol for a single owned arithmetic value.
#pragma once
#include "PureExchange.hpp"

namespace pork {
inline const clang::FieldDecl* scalarOwnerField(const clang::CXXRecordDecl* rd, OwningFields& owners) {
  using namespace clang;
  if (!rd || !rd->hasDefinition()) return nullptr;
  rd = rd->getDefinition();
  if (rd->getNumBases() || rd->isPolymorphic() || rd->field_empty() ||
      std::distance(rd->field_begin(), rd->field_end()) != 1) return nullptr;
  const auto* f = *rd->field_begin();
  if (!f->getType()->isPointerType() || !f->getType()->getPointeeType()->isArithmeticType() ||
      f->getType()->getPointeeType().isVolatileQualified() || !owners.owning(f)) return nullptr;
  const auto* dtor = rd->getDestructor();
  const auto* body = dtor ? dyn_cast_or_null<CompoundStmt>(dtor->getBody()) : nullptr;
  const auto* del = body && body->size() == 1 ? dyn_cast<CXXDeleteExpr>(body->body_front()) : nullptr;
  return del && !del->isArrayForm() && owners.sanctioned(del) &&
         owning_detail::isThisField(del->getArgument()->IgnoreParenImpCasts(), *f) ? f : nullptr;
}

inline const clang::FieldDecl* scalarMoveConstructor(const clang::CXXConstructorDecl& ctor, OwningFields& owners) {
  using namespace clang;
  if (!ctor.isMoveConstructor() || ctor.getNumParams() != 1 || ctor.getNumCtorInitializers() != 1)
    return nullptr;
  const auto* body = dyn_cast_or_null<CompoundStmt>(ctor.getBody());
  if (!body || !body->body_empty()) return nullptr;
  const auto* f = scalarOwnerField(ctor.getParent(), owners);
  const auto* i = *ctor.init_begin();
  return f && i->getMember() == f && owning_detail::literalExchange(i->getInit()) &&
         owning_detail::exchangeFrom(i->getInit(), *f, ctor.getParamDecl(0), ctor.getASTContext()) ? f : nullptr;
}
}  // namespace pork
