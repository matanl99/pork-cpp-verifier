// Closed move assignment protocols shared by the checkers and translator.
#pragma once
#include "ScalarOwner.hpp"
#include "Move.hpp"
#include "LocalCheck.hpp"

namespace pork {
inline bool scalarAssignment(const clang::CXXMethodDecl& m, OwningFields& owners) {
  using namespace clang;
  if (!m.isMoveAssignmentOperator() || !m.isUserProvided() || m.getNumParams() != 1) return false;
  const auto* f = scalarOwnerField(m.getParent(), owners);
  const auto* body = dyn_cast_or_null<CompoundStmt>(m.getBody());
  if (!f || !body || body->size() < 2) return false;
  auto it = body->body_begin();
  while (it != body->body_end() && postCondition(*it)) ++it;
  if (body->body_end() - it != 2) return false;
  const auto* test = dyn_cast<IfStmt>(*it);
  if (!test || test->isConstexpr() || test->isConsteval() || test->getInit() ||
      test->getConditionVariable() || test->getElse()) return false;
  const auto* block = dyn_cast<CompoundStmt>(test->getThen());
  if (!block || block->size() != 2) return false;
  const auto* expr = dyn_cast<Expr>(block->body_back());
  const auto* assign = expr ? dyn_cast<BinaryOperator>(owning_detail::skipParens(expr)) : nullptr;
  OwningUses uses;
  return assign && owning_detail::literalExchange(assign->getRHS()) &&
         !owning_detail::moveAssignProblem(m, *f, uses);
}

// A single record payload can travel by value when the field proof
// established ownership and copying the payload runs no user code.
inline const clang::FieldDecl* translatedRecordOwner(const clang::CXXRecordDecl* rd, OwningFields& owners) {
  using namespace clang;
  if (!rd || !rd->hasDefinition()) return nullptr;
  rd = rd->getDefinition();
  if (rd->getNumBases() || rd->isPolymorphic() ||
      std::distance(rd->field_begin(), rd->field_end()) != 1) return nullptr;
  const auto* f = *rd->field_begin();
  if (!f->getType()->isPointerType()) return nullptr;
  const auto t = f->getType()->getPointeeType();
  const auto* value = t->getAsCXXRecordDecl();
  if (!value || !value->hasDefinition() || t.isVolatileQualified() ||
      !value->getDefinition()->isAggregate() || !t.isTriviallyCopyableType(rd->getASTContext()) ||
      !owners.owning(f)) return nullptr;
  return f;
}

inline bool translatedAssignment(const clang::CXXMethodDecl& m, OwningFields& owners) {
  if (!m.isMoveAssignmentOperator()) return false;
  for (const auto* f : m.getParent()->fields())
    if (arrayLength(*f)) return true;
  if (const auto* f = translatedRecordOwner(m.getParent(), owners)) {
    OwningUses uses;
    return m.isUserProvided() && m.getNumParams() == 1 &&
           !owning_detail::moveAssignProblem(m, *f, uses);
  }
  // A single owned value whose field proof (STN-106) holds: the body is
  // translated as written, each statement as for any method.
  if (scalarOwnerField(m.getParent(), owners) && m.isUserProvided() && m.getNumParams() == 1) return true;
  return scalarAssignment(m, owners);
}

// No alias inference: both operands must name the very same local variable.
inline bool guardedSelfMove(const clang::Stmt* s, OwningFields& owners) {
  using namespace clang;
  const auto* op = dyn_cast_or_null<CXXOperatorCallExpr>(s);
  if (!op || op->getOperator() != OO_Equal || op->getNumArgs() != 2) return false;
  const auto* m = dyn_cast_or_null<CXXMethodDecl>(op->getDirectCallee());
  const auto* lhs = dyn_cast<DeclRefExpr>(op->getArg(0)->IgnoreParens());
  const auto* arg = moveArg(op->getArg(1));
  const auto* rhs = arg ? dyn_cast<DeclRefExpr>(arg->IgnoreParens()) : nullptr;
  const auto* v = lhs ? dyn_cast<VarDecl>(lhs->getDecl()) : nullptr;
  if (!m || !v || !rhs || rhs->getDecl() != v || !v->isLocalVarDecl() || !v->hasLocalStorage() ||
      v->getType()->isReferenceType()) return false;
  // A verified array method has separate transitions for identical operands.
  if (m->isMoveAssignmentOperator()) {
    const auto* effects = owners.transitions(m);
    if (effects && effects->size() == 1 && effects->front().hasPeer && arrayLength(*effects->front().field))
      return true;
  }
  return owners.permitsSelf(m) || scalarAssignment(*m, owners);
}
}  // namespace pork
