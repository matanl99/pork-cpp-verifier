// Closed summaries for a private, resettable ownership slot.
#include "OwningField.hpp"

using namespace clang;

namespace pork {
namespace {
const ValueDecl* nameOf(const Expr* e) {
  const auto* ref = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  return ref ? ref->getDecl() : nullptr;
}

bool slot(const Expr* e, const FieldDecl& f, const ValueDecl* source = nullptr) {
  const auto* m = dyn_cast<MemberExpr>(e->IgnoreParenImpCasts());
  if (!m || m->getMemberDecl() != &f) return false;
  return source ? nameOf(m->getBase()) == source : isa<CXXThisExpr>(m->getBase()->IgnoreParenImpCasts());
}

bool emptyValue(const Expr* e) {
  return e && isa<CXXNullPtrLiteralExpr>(e->IgnoreParenImpCasts());
}

bool clears(const Stmt* s, const CXXMethodDecl* clear) {
  const auto* call = dyn_cast<CXXMemberCallExpr>(s);
  return call && call->getMethodDecl() == clear && !call->getNumArgs() &&
         isa<CXXThisExpr>(call->getImplicitObjectArgument()->IgnoreParenImpCasts());
}

const BinaryOperator* writeSlot(const Stmt* s, const FieldDecl& f, const ValueDecl* source = nullptr) {
  const auto* b = dyn_cast<BinaryOperator>(s);
  return b && b->getOpcode() == BO_Assign && slot(b->getLHS(), f, source) ? b : nullptr;
}

bool guardedAssignment(const CompoundStmt* block, const ParmVarDecl* other,
                       const CompoundStmt*& body, OwningUses& uses) {
  if (block->size() != 2) return false;
  const auto* test = dyn_cast<IfStmt>(block->body_front());
  const auto* ret = dyn_cast<ReturnStmt>(block->body_back());
  if (!test || test->isConsteval() || test->isConstexpr() || test->getInit() ||
      test->getConditionVariable() || test->getElse() || !ret || !ret->getRetValue()) return false;
  const auto* result = dyn_cast<UnaryOperator>(ret->getRetValue()->IgnoreParenImpCasts());
  const auto* guard = dyn_cast<BinaryOperator>(test->getCond()->IgnoreParenImpCasts());
  if (!result || result->getOpcode() != UO_Deref ||
      !isa<CXXThisExpr>(result->getSubExpr()->IgnoreParenImpCasts()) ||
      !guard || guard->getOpcode() != BO_NE || !isa<CXXThisExpr>(guard->getLHS()->IgnoreParenImpCasts()))
    return false;
  const auto* addr = dyn_cast<UnaryOperator>(guard->getRHS()->IgnoreParenImpCasts());
  if (!addr || addr->getOpcode() != UO_AddrOf || nameOf(addr->getSubExpr()) != other) return false;
  uses.sanctioned.insert(guard);
  body = dyn_cast<CompoundStmt>(test->getThen());
  return body != nullptr;
}

bool moveSlot(const CXXMethodDecl* m, const CompoundStmt* block, const FieldDecl& f,
              const CXXMethodDecl* clear, OwningUses& uses) {
  if (m->getNumParams() != 1 || !m->getType()->castAs<FunctionProtoType>()->isNothrow()) return false;
  const auto* other = m->getParamDecl(0);
  const Expr* from = nullptr;
  if (const auto* c = dyn_cast<CXXConstructorDecl>(m)) {
    if (c->getNumCtorInitializers() != 1 || block->size() != 1) return false;
    const auto* i = *c->init_begin();
    if (i->getMember() != &f) return false;
    from = i->getInit();
  } else {
    if (!guardedAssignment(block, other, block, uses) || block->size() != 3 ||
        !clears(block->body_front(), clear)) return false;
    const auto* take = writeSlot(block->body_begin()[1], f);
    if (!take) return false;
    uses.sanctioned.insert(take);
    from = take->getRHS();
  }
  const auto* reset = writeSlot(block->body_back(), f, other);
  if (!reset || !emptyValue(reset->getRHS()) || !slot(from, f, other)) return false;
  uses.sanctioned.insert(from->IgnoreParenImpCasts());
  uses.sanctioned.insert(reset);
  return true;
}

// Copying delegates allocation to the same checked operation. No
// pointer is installed until allocation has completed successfully.
bool copySlot(const CXXMethodDecl* m, const CompoundStmt* block, const FieldDecl& f,
              const CXXMethodDecl* clear, OwningUses& uses) {
  if (m->getNumParams() != 1) return false;
  const auto* other = m->getParamDecl(0);
  if (!other->getType()->isLValueReferenceType() ||
      !other->getType().getNonReferenceType().isConstQualified()) return false;
  if (const auto* c = dyn_cast<CXXConstructorDecl>(m)) {
    if (block->size() != 1) return false;
    for (const auto* i : c->inits())
      if (!i->isInClassMemberInitializer()) return false;
  } else if (!guardedAssignment(block, other, block, uses) || block->size() != 2 ||
             !clears(block->body_front(), clear)) return false;
  const auto* test = dyn_cast<IfStmt>(block->body_back());
  if (!test || test->getInit() || test->getConditionVariable() || test->isConsteval() ||
      test->isConstexpr() || test->getElse() || !slot(test->getCond(), f, other)) return false;
  const auto* call = dyn_cast<CXXMemberCallExpr>(test->getThen());
  if (!call || call->getNumArgs() != 1 || !call->getMethodDecl() ||
      !call->getMethodDecl()->getIdentifier() || call->getMethodDecl()->getName() != "allocate" ||
      !isa<CXXThisExpr>(call->getImplicitObjectArgument()->IgnoreParenImpCasts())) return false;
  const auto* u = dyn_cast<UnaryOperator>(call->getArg(0)->IgnoreParenImpCasts());
  return u && u->getOpcode() == UO_Deref && slot(u->getSubExpr(), f, other);
}

bool shape(const FieldDecl& f, OwningUses& uses) {
  const auto* rd = dyn_cast<CXXRecordDecl>(f.getParent());
  if (!rd || !rd->isCompleteDefinition() || rd->isUnion() || rd->getNumBases() || rd->isPolymorphic() ||
      rd->isDependentContext() || rd->isLocalClass() || isa<ClassTemplateSpecializationDecl>(rd) ||
      !rd->friends().empty() || f.getAccess() != AS_private || f.isMutable() ||
      !f.getType()->isPointerType() || f.getType().isVolatileQualified() ||
      !f.getType()->getPointeeType()->isArithmeticType() ||
      !emptyValue(f.getInClassInitializer())) return false;
  const CXXMethodDecl* clear = nullptr;
  for (const Decl* d : rd->decls()) {
    if (d == &f || isa<AccessSpecDecl>(d)) continue;
    if (const auto* c = dyn_cast<CXXRecordDecl>(d); c && c->isInjectedClassName()) continue;
    const auto* m = dyn_cast<CXXMethodDecl>(d);
    if (!m || m->isStatic() || m->isTemplated()) return false;
    if (m->getIdentifier() && m->getName() == "clear") clear = m;
  }
  if (!clear || clear->getNumParams() || !clear->getReturnType()->isVoidType()) return false;
  bool init = false, finish = false, copy = false, assign = false;
  for (const auto* m : rd->methods()) {
    if (m->isDeleted()) {
      if (const auto* c = dyn_cast<CXXConstructorDecl>(m)) copy |= c->isCopyConstructor();
      assign |= m->isCopyAssignmentOperator();
      continue;
    }
    const auto* block = dyn_cast_or_null<CompoundStmt>(m->getBody());
    if (!block || m->isImplicit()) return false;
    for (const auto* p : m->parameters())
      if (p->hasDefaultArg()) return false;
    if (m->isCopyAssignmentOperator() ||
        (isa<CXXConstructorDecl>(m) && cast<CXXConstructorDecl>(m)->isCopyConstructor())) {
      if (!copySlot(m, block, f, clear, uses)) return false;
      copy |= isa<CXXConstructorDecl>(m);
      assign |= m->isCopyAssignmentOperator();
    } else if (m->isMoveAssignmentOperator() ||
        (isa<CXXConstructorDecl>(m) && cast<CXXConstructorDecl>(m)->isMoveConstructor())) {
      if (!moveSlot(m, block, f, clear, uses)) return false;
    } else if (const auto* c = dyn_cast<CXXConstructorDecl>(m)) {
      if (c->getNumParams() || !block->body_empty()) return false;
      for (const auto* i : c->inits())
        if (!i->isInClassMemberInitializer() && !emptyValue(i->getInit())) return false;
      init = true;
    } else if (isa<CXXDestructorDecl>(m)) {
      if (block->size() != 1 || !clears(block->body_front(), clear)) return false;
      finish = true;
    } else if (m->getIdentifier() && m->getName() == "value") {
      const auto* ret = block->size() == 1 ? dyn_cast<ReturnStmt>(block->body_front()) : nullptr;
      const auto* u = ret && ret->getRetValue()
                          ? dyn_cast<UnaryOperator>(ret->getRetValue()->IgnoreParenImpCasts()) : nullptr;
      QualType t = m->getReturnType();
      if (!m->isConst() || m->getNumParams() || !t->isLValueReferenceType() ||
          !t.getNonReferenceType().isConstQualified() ||
          !rd->getASTContext().hasSameUnqualifiedType(t.getNonReferenceType(), f.getType()->getPointeeType()) ||
          !u || u->getOpcode() != UO_Deref || !slot(u->getSubExpr(), f)) return false;
    } else if (m == clear) {
      if (block->size() != 2) return false;
      const auto* d = dyn_cast<CXXDeleteExpr>(block->body_front());
      const auto* a = writeSlot(block->body_back(), f);
      if (!d || d->isArrayForm() || !slot(d->getArgument(), f) || !a || !emptyValue(a->getRHS())) return false;
      uses.sanctioned.insert(d);
      uses.sanctioned.insert(a);
    } else {
      if (!m->getIdentifier() || m->getName() != "allocate" || m->getNumParams() != 1 ||
          !m->getReturnType()->isVoidType() || !m->getParamDecl(0)->getType()->isArithmeticType() ||
          block->size() != 2 || !clears(block->body_front(), clear)) return false;
      const auto* a = writeSlot(block->body_back(), f);
      const auto* n = a ? dyn_cast<CXXNewExpr>(a->getRHS()->IgnoreParenImpCasts()) : nullptr;
      if (!n || n->isArray() || n->getNumPlacementArgs() || !n->getInitializer() ||
          nameOf(n->getInitializer()) != m->getParamDecl(0) ||
          !rd->getASTContext().hasSameUnqualifiedType(n->getAllocatedType(), f.getType()->getPointeeType()))
        return false;
      uses.sanctioned.insert(n);
      uses.sanctioned.insert(a);
    }
  }
  return init && finish && copy && assign;
}

bool resetType(QualType t) {
  const auto* rd = t->getAsCXXRecordDecl();
  if (!rd || !rd->hasDefinition() || rd->getDefinition()->field_empty()) return false;
  OwningUses uses;
  return shape(**rd->getDefinition()->field_begin(), uses);
}
}  // namespace

bool resetField(const FieldDecl& f, OwningUses& uses) {
  OwningUses local;
  if (!shape(f, local)) return false;
  uses.sanctioned.insert(local.sanctioned.begin(), local.sanctioned.end());
  return true;
}

bool resetFunction(const FunctionDecl& fd, std::optional<std::string>& failure) {
  if (const auto* m = dyn_cast<CXXMethodDecl>(&fd)) {
    OwningUses uses;
    return !m->getParent()->field_empty() && shape(**m->getParent()->field_begin(), uses);
  }
  const auto* block = dyn_cast_or_null<CompoundStmt>(fd.getBody());
  if (!block || block->body_empty()) return false;
  const auto* decl = dyn_cast<DeclStmt>(block->body_front());
  if (!decl || !decl->isSingleDecl()) return false;
  const auto* v = dyn_cast<VarDecl>(decl->getSingleDecl());
  if (!v || !v->hasLocalStorage() || !resetType(v->getType())) return false;
  // Normal summaries describe the completed allocation. A handler can
  // instead see the empty slot left by an interrupted allocation.
  std::vector<const Stmt*> pending{block};
  while (!pending.empty()) {
    const Stmt* s = pending.back();
    pending.pop_back();
    if (isa<CXXTryStmt>(s)) {
      failure = "local ownership: handler may observe an interrupted field update";
      break;
    }
    for (const Stmt* child : s->children())
      if (child) pending.push_back(child);
  }
  return true;
}
}  // namespace pork
