// Closed region proofs. No address or loan may cross an operation boundary.
#include "OwningField.hpp"

using namespace clang;

namespace pork {
namespace {
using Calls = std::vector<const FunctionDecl*>;

const ValueDecl* name(const Expr* e) {
  const auto* r = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  return r ? r->getDecl() : nullptr;
}

const VarDecl* local(const Stmt* s) {
  const auto* d = dyn_cast<DeclStmt>(s);
  const auto* v = d && d->isSingleDecl() ? dyn_cast<VarDecl>(d->getSingleDecl()) : nullptr;
  return v && v->hasLocalStorage() && !v->hasAttrs() && v->hasInit() &&
                 !v->getType().isVolatileQualified() ? v : nullptr;
}

bool field(const Expr* e, const FieldDecl* f, const ValueDecl* base = nullptr) {
  const auto* m = dyn_cast<MemberExpr>(e->IgnoreParenImpCasts());
  if (!m || m->getMemberDecl() != f) return false;
  return base ? name(m->getBase()) == base : isa<CXXThisExpr>(m->getBase()->IgnoreParenImpCasts());
}

const Expr* store(const Stmt* s, const FieldDecl* f, const ValueDecl* base = nullptr) {
  const auto* b = dyn_cast<BinaryOperator>(s);
  return b && b->getOpcode() == BO_Assign && field(b->getLHS(), f, base)
             ? b->getRHS()->IgnoreParenImpCasts() : nullptr;
}

bool pointerTo(QualType t, const CXXRecordDecl* rd) {
  return t->isPointerType() && !t.hasQualifiers() && !t->getPointeeType().hasQualifiers() &&
         t->getPointeeType()->getAsCXXRecordDecl() == rd;
}

bool null(const Expr* e) {
  return e && isa<CXXNullPtrLiteralExpr>(e->IgnoreParenImpCasts());
}

const CompoundStmt* guarded(const Stmt* s, const FieldDecl* root) {
  const auto* test = dyn_cast<IfStmt>(s);
  if (!test || test->isConstexpr() || test->isConsteval() || test->getInit() ||
      test->getConditionVariable() || test->getElse() || !field(test->getCond(), root)) return nullptr;
  return dyn_cast<CompoundStmt>(test->getThen());
}

bool allocation(const CXXNewExpr* n, Calls& calls) {
  if (!n || n->isArray() || n->getNumPlacementArgs() ||
      !owning_detail::globalAllocation(n->getOperatorNew())) return false;
  calls.push_back(n->getOperatorNew());
  if (const auto* d = n->getOperatorDelete()) {
    if (!owning_detail::globalAllocation(d)) return false;
    calls.push_back(d);
  }
  return true;
}

bool release(const CXXDeleteExpr* d, Calls& calls) {
  if (!d || d->isArrayForm() || !owning_detail::globalAllocation(d->getOperatorDelete())) return false;
  calls.push_back(d->getOperatorDelete());
  return true;
}

bool selfCall(const Stmt* s, const CXXMethodDecl* target, Calls& calls) {
  const auto* c = dyn_cast<CXXMemberCallExpr>(s);
  if (!c || !target || c->getMethodDecl() != target || c->getNumArgs() ||
      !isa<CXXThisExpr>(c->getImplicitObjectArgument()->IgnoreParenImpCasts())) return false;
  calls.push_back(target);
  return true;
}

struct Chain {
  const FieldDecl* head = nullptr;
  const FieldDecl* next = nullptr;
  const FieldDecl* prev = nullptr;
  const CXXRecordDecl* node = nullptr;
  const CXXMethodDecl* pop = nullptr;
  const CXXMethodDecl* clear = nullptr;

  bool layout(const CXXRecordDecl& rd) {
    for (const auto* f : rd.fields()) {
      if (head || f->getAccess() != AS_private || f->isMutable() || !null(f->getInClassInitializer())) return false;
      head = f;
    }
    for (const Decl* d : rd.decls()) {
      if (isa<AccessSpecDecl, FieldDecl, CXXMethodDecl>(d)) continue;
      const auto* r = dyn_cast<CXXRecordDecl>(d);
      if (!r) return false;
      if (r->isInjectedClassName()) continue;
      if (node || r->getAccess() != AS_private || !r->isCompleteDefinition()) return false;
      node = r;
    }
    if (!head || !node || !pointerTo(head->getType(), node) || !node->isAggregate() ||
        node->isUnion() || node->getNumBases() || !node->isTrivial() || !node->friends().empty() ||
        (std::distance(node->field_begin(), node->field_end()) != 2 &&
         std::distance(node->field_begin(), node->field_end()) != 3)) return false;
    for (const Decl* d : node->decls()) {
      if (isa<FieldDecl>(d) || d->isImplicit()) continue;
      return false;
    }
    auto it = node->field_begin();
    next = *it++;
    if (std::distance(it, node->field_end()) == 2) {
      prev = *it++;
      if (!pointerTo(prev->getType(), node) || prev->isMutable()) return false;
    }
    const auto* value = *it;
    return pointerTo(next->getType(), node) && !next->isMutable() && !value->isBitField() &&
           !value->isMutable() && node->getASTContext().hasSameType(value->getType(), node->getASTContext().IntTy);
  }

  bool link(const Expr* e, bool second) const {
    if (!second) return field(e, head);
    const auto* m = dyn_cast<MemberExpr>(e->IgnoreParenImpCasts());
    return m && m->getMemberDecl() == next && field(m->getBase(), head);
  }

  bool simple(const IfStmt* test) const {
    return test && !test->isConsteval() && !test->isConstexpr() &&
           !test->getInit() && !test->getConditionVariable() && !test->getElse();
  }

  // Repair the surviving successor before the old head can be destroyed.
  bool repair(const Stmt* s, bool second, const VarDecl* fresh = nullptr) const {
    const auto* test = dyn_cast<IfStmt>(s);
    if (!simple(test) || !link(test->getCond(), second)) return false;
    const auto* b = dyn_cast<BinaryOperator>(test->getThen());
    if (!b || b->getOpcode() != BO_Assign) return false;
    const auto* lhs = dyn_cast<MemberExpr>(b->getLHS()->IgnoreParenImpCasts());
    if (!lhs || lhs->getMemberDecl() != prev || !link(lhs->getBase(), second)) return false;
    if (fresh) return name(b->getRHS()) == fresh;
    return second ? field(b->getRHS(), head) : null(b->getRHS());
  }

  bool prepend(const CompoundStmt* block, const ParmVarDecl* arg, Calls& calls) const {
    if (block->size() != 3 || !arg->getASTContext().hasSameType(arg->getType(), arg->getASTContext().IntTy))
      return false;
    const auto* fresh = local(block->body_front());
    if (!fresh || !pointerTo(fresh->getType(), node)) return false;
    const auto* n = dyn_cast<CXXNewExpr>(fresh->getInit());
    if (!allocation(n, calls) || !pointerTo(n->getType(), node)) return false;
    const auto* list = dyn_cast_or_null<InitListExpr>(n->getInitializer());
    const auto* publish = store(block->body_back(), head);
    return list && list->getNumInits() == 3 && field(list->getInit(0), head) &&
           null(list->getInit(1)) && name(list->getInit(2)) == arg &&
           repair(block->body_begin()[1], false, fresh) && publish && name(publish) == fresh;
  }

  bool erase(const Stmt* s, bool second, Calls& calls) const {
    const auto* test = dyn_cast<IfStmt>(s);
    if (!simple(test)) return false;
    if (second) {
      const auto* both = dyn_cast<BinaryOperator>(test->getCond()->IgnoreParenImpCasts());
      if (!both || both->getOpcode() != BO_LAnd || !field(both->getLHS(), head) || !link(both->getRHS(), true))
        return false;
    } else if (!field(test->getCond(), head)) return false;
    const auto* block = dyn_cast<CompoundStmt>(test->getThen());
    if (!block || block->size() != 4) return false;
    const auto* old = local(block->body_front());
    const auto* replace = dyn_cast<BinaryOperator>(block->body_begin()[1]);
    const auto* d = dyn_cast<CXXDeleteExpr>(block->body_back());
    return old && pointerTo(old->getType(), node) && link(old->getInit(), second) &&
           replace && replace->getOpcode() == BO_Assign && link(replace->getLHS(), second) &&
           field(replace->getRHS(), next, old) && repair(block->body_begin()[2], second) &&
           release(d, calls) && name(d->getArgument()) == old;
  }

  // Publication is the final store. If new throws the old region is unchanged.
  bool push(const Stmt* s, const ParmVarDecl* arg, Calls& calls) const {
    const auto* n = dyn_cast_or_null<CXXNewExpr>(store(s, head));
    if (!allocation(n, calls) || !pointerTo(n->getType(), node)) return false;
    const auto* list = dyn_cast_or_null<InitListExpr>(n->getInitializer());
    return list && list->getNumInits() == 2 && field(list->getInit(0), head) && name(list->getInit(1)) == arg;
  }

  // Open the region, detach its tail and discharge the old head.
  bool detach(const CompoundStmt* block, Calls& calls) const {
    if (!block || block->size() != 3) return false;
    const auto* old = local(block->body_front());
    const auto* tail = store(block->body_begin()[1], head);
    const auto* d = dyn_cast<CXXDeleteExpr>(block->body_back());
    return old && pointerTo(old->getType(), node) && field(old->getInit(), head) &&
           tail && field(tail, next, old) && release(d, calls) && name(d->getArgument()) == old;
  }

  bool method(const CXXMethodDecl* m, const CompoundStmt* body, Calls& calls) const {
    if (prev && m->getNumParams() == 1) return prepend(body, m->getParamDecl(0), calls);
    if (body->size() != 1) return false;
    const auto* s = body->body_front();
    if (isa<CXXDestructorDecl>(m) && selfCall(s, clear, calls)) return true;
    if (isa<CXXDestructorDecl>(m) || m == clear) {
      // Each iteration reestablishes the closed region with one fewer
      // node. The false edge leaves exactly the empty region.
      const auto* w = dyn_cast<WhileStmt>(s);
      if (!w || w->getConditionVariable() || !field(w->getCond(), head)) return false;
      if (selfCall(w->getBody(), pop, calls)) return true;
      const auto* block = dyn_cast<CompoundStmt>(w->getBody());
      return block && ((block->size() == 1 && selfCall(block->body_front(), pop, calls)) ||
                       (!prev && detach(block, calls)));
    }
    if (prev) return !m->getNumParams() && erase(s, m != pop, calls);
    if (m == pop) return detach(guarded(s, head), calls);
    return m->getNumParams() == 1 && m->getASTContext().hasSameType(m->getParamDecl(0)->getType(),
        m->getASTContext().IntTy) && push(s, m->getParamDecl(0), calls);
  }
};

struct Tree {
  const FieldDecl* child[2]{};
  const CXXRecordDecl* type = nullptr;

  bool layout(const CXXRecordDecl& rd) {
    type = &rd;
    unsigned n = 0;
    for (const Decl* d : rd.decls()) {
      if (isa<AccessSpecDecl, CXXMethodDecl>(d)) continue;
      if (const auto* c = dyn_cast<CXXRecordDecl>(d); c && c->isInjectedClassName()) continue;
      const auto* f = dyn_cast<FieldDecl>(d);
      if (!f || n == 2 || !pointerTo(f->getType(), type) || f->getAccess() != AS_private ||
          f->isMutable() || !null(f->getInClassInitializer())) return false;
      child[n++] = f;
    }
    return n == 2;
  }

  bool method(const CXXMethodDecl* m, const CompoundStmt* body, Calls& calls) const {
    if (m->getNumParams()) return false;
    if (isa<CXXDestructorDecl>(m)) {
      // Structural induction: each non-null child is a strictly smaller,
      // disjoint tree. The same destructor proof applies to both.
      if (body->size() != 2) return false;
      for (unsigned i = 0; i < 2; ++i) {
        const auto* d = dyn_cast<CXXDeleteExpr>(body->body_begin()[i]);
        if (!release(d, calls) || !field(d->getArgument(), child[i])) return false;
      }
      return true;
    }
    if (body->size() != 1) return false;
    const auto* test = dyn_cast<IfStmt>(body->body_front());
    if (!test || test->isConsteval() || test->isConstexpr() || test->getInit() ||
        test->getConditionVariable() || test->getElse()) return false;
    // Calls through an occupied child operate on a strict subregion.
    for (const auto* f : child) {
      if (!field(test->getCond(), f)) continue;
      const auto* c = dyn_cast<CXXMemberCallExpr>(test->getThen());
      if (!c || !c->getMethodDecl() || c->getMethodDecl()->getParent() != type ||
          c->getNumArgs() || isa<CXXDestructorDecl>(c->getMethodDecl()) ||
          !field(c->getImplicitObjectArgument(), f)) return false;
      calls.push_back(c->getMethodDecl());
      return true;
    }
    const auto* guard = dyn_cast<UnaryOperator>(test->getCond()->IgnoreParenImpCasts());
    const auto* block = dyn_cast<CompoundStmt>(test->getThen());
    if (!guard || guard->getOpcode() != UO_LNot || !block || block->body_empty()) return false;
    unsigned dst = field(guard->getSubExpr(), child[0]) ? 0 : 1;
    if (!field(guard->getSubExpr(), child[dst])) return false;
    const auto* value = store(block->body_front(), child[dst]);
    if (!value) return false;
    if (block->size() == 1) {
      const auto* n = dyn_cast<CXXNewExpr>(value);
      if (!allocation(n, calls) || !pointerTo(n->getType(), type)) return false;
      const auto* ctor = dyn_cast_or_null<CXXConstructExpr>(n->getInitializer());
      if (!ctor || ctor->getNumArgs() || !ctor->getConstructor()->isDefaultConstructor()) return false;
      calls.push_back(ctor->getConstructor());
      return true;
    }
    return block->size() == 2 && field(value, child[1 - dst]) &&
           null(store(block->body_back(), child[1 - dst]));
  }
};

bool region(const CXXRecordDecl& rd, const CXXMethodDecl* current, Calls& calls) {
  if (!rd.isCompleteDefinition() || rd.isUnion() || rd.isPolymorphic() || rd.getNumBases() ||
      rd.isDependentContext() || rd.isLocalClass() || !rd.friends().empty() ||
      isa<ClassTemplateSpecializationDecl>(rd)) return false;
  Chain shape;
  Tree tree;
  const bool binary = tree.layout(rd);
  if (!binary && !shape.layout(rd)) return false;
  for (const auto* m : rd.methods())
    if (!m->isDeleted() && !isa<CXXConstructorDecl, CXXDestructorDecl>(m) && !m->getNumParams()) {
      const auto* body = dyn_cast_or_null<CompoundStmt>(m->getBody());
      if (!body || body->size() != 1) return false;
      if (isa<WhileStmt>(body->body_front())) shape.clear = m;
      else if (!binary && guarded(body->body_front(), shape.head)) shape.pop = m;
    }
  bool init = false, finish = false, copy = false, assign = false;
  for (const auto* m : rd.methods()) {
    const auto* ctor = dyn_cast<CXXConstructorDecl>(m);
    if (m->isDeleted()) {
      copy |= ctor && ctor->isCopyConstructor();
      assign |= m->isCopyAssignmentOperator();
      continue;
    }
    const auto* body = dyn_cast_or_null<CompoundStmt>(m->getBody());
    if (!body || !m->doesThisDeclarationHaveABody() || m->isStatic() || m->isVariadic() || m->isImplicit() || m->isTemplated() ||
        m->isConst() || m->isVolatile() || m->hasAttrs()) return false;
    for (const auto* p : m->parameters())
      if (p->hasDefaultArg() || p->hasAttrs()) return false;
    if (ctor) {
      if (ctor->getNumParams() || !body->body_empty()) return false;
      for (const auto* i : ctor->inits())
        if (!i->isInClassMemberInitializer()) return false;
      init = true;
    } else {
      Calls direct;
      if (!m->getReturnType()->isVoidType() || !(binary ? tree.method(m, body, direct) : shape.method(m, body, direct))) return false;
      if (m == current) calls = std::move(direct);
      finish |= isa<CXXDestructorDecl>(m);
    }
  }
  return init && finish && copy && assign;
}
}  // namespace

// This grammar is closed over an entire class and clients with one local
// object. Its only observable effects are the recorded direct calls.
bool closedRegion(const FunctionDecl& fd, std::vector<const FunctionDecl*>& calls) {
  if (fd.isTemplated() || fd.isVariadic()) return false;
  if (const auto* m = dyn_cast<CXXMethodDecl>(&fd))
    return !m->getParent()->field_empty() && region(*m->getParent(), m, calls);
  if (!fd.getReturnType()->isVoidType() || fd.getNumParams() || fd.hasAttrs()) return false;
  const auto* block = dyn_cast_or_null<CompoundStmt>(fd.getBody());
  if (!block || block->body_empty()) return false;
  const auto* v = local(block->body_front());
  if (!v || v->getType().hasQualifiers() || !v->getType()->isRecordType()) return false;
  const auto* ctor = dyn_cast<CXXConstructExpr>(v->getInit());
  if (!ctor || ctor->getNumArgs() || !ctor->getConstructor()->isDefaultConstructor()) return false;
  const auto* rd = ctor->getConstructor()->getParent();
  if (!region(*rd, nullptr, calls)) return false;
  calls.push_back(ctor->getConstructor());
  calls.push_back(rd->getDestructor());
  for (auto it = block->body_begin() + 1; it != block->body_end(); ++it) {
    const auto* c = dyn_cast<CXXMemberCallExpr>(*it);
    if (!c || !c->getMethodDecl() || c->getMethodDecl()->getParent() != rd ||
        isa<CXXDestructorDecl>(c->getMethodDecl()) || name(c->getImplicitObjectArgument()) != v) return false;
    for (const auto* arg : c->arguments())
      if (!isa<IntegerLiteral>(arg->IgnoreParens())) return false;
    calls.push_back(c->getMethodDecl());
  }
  return true;
}
}  // namespace pork
