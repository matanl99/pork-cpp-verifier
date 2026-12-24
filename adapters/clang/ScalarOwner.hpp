// Closed STN-106 protocol for a single owned arithmetic value.
#pragma once
#include "PureExchange.hpp"

namespace pork {
// `f`, `f != nullptr` or `nullptr != f` on this->f.
inline bool nonNullTest(const clang::Expr* cond, const clang::FieldDecl& f) {
  using namespace clang;
  const Expr* e = cond->IgnoreParenImpCasts();
  if (const auto* b = dyn_cast<BinaryOperator>(e); b && b->getOpcode() == BO_NE) {
    ASTContext& ctx = f.getASTContext();
    if (owning_detail::nullConstant(b->getRHS(), ctx)) e = b->getLHS()->IgnoreParenImpCasts();
    else if (owning_detail::nullConstant(b->getLHS(), ctx)) e = b->getRHS()->IgnoreParenImpCasts();
    else return false;
  }
  return owning_detail::isThisField(e, f);
}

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
  const Stmt* only = body && body->size() == 1 ? body->body_front() : nullptr;
  // `if (f) delete f;` or `if (f != nullptr) delete f;`: deleting a null
  // pointer does nothing, so this is the same destructor.
  if (const auto* test = dyn_cast_or_null<IfStmt>(only);
      test && !test->getElse() && !test->getInit() && !test->getConditionVariable() && !test->isConstexpr() &&
      !test->isConsteval() && nonNullTest(test->getCond(), *f)) {
    only = test->getThen();
    if (const auto* block = dyn_cast<CompoundStmt>(only)) only = block->size() == 1 ? block->body_front() : nullptr;
  }
  const auto* del = dyn_cast_or_null<CXXDeleteExpr>(only);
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
