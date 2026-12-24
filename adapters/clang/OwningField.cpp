// STN-106: the bodies of OwningField.hpp, out of the header so that a
// change in them rebuilds one unit instead of every unit that includes it.
#include "OwningField.hpp"

namespace pork {

namespace owning_detail {

bool mentionsField(const clang::Stmt* s, const clang::FieldDecl& f) {
  using namespace clang;
  if (s == nullptr) return false;
  if (const auto* m = dyn_cast<MemberExpr>(s); m != nullptr && m->getMemberDecl() == &f) return true;
  if (const auto* r = dyn_cast<DeclRefExpr>(s); r != nullptr && r->getDecl() == &f) return true;
  for (const Stmt* c : s->children())
    if (mentionsField(c, f)) return true;
  return false;
}

const Expr* skipParens(const Expr* e) {
  for (;;) {
    e = e->IgnoreParens();
    if (const auto* w = dyn_cast<ExprWithCleanups>(e)) {
      e = w->getSubExpr();
      continue;
    }
    return e;
  }
}

bool isThisField(const Expr* e, const FieldDecl& f) {
  const auto* m = dyn_cast<MemberExpr>(skipParens(e));
  return m != nullptr && m->getMemberDecl() == &f && m->isArrow() &&
         isa<CXXThisExpr>(m->getBase()->IgnoreParenImpCasts());
}

bool nullConstant(const Expr* e, ASTContext& ctx) {
  return e->IgnoreParenImpCasts()->isNullPointerConstant(ctx, Expr::NPC_ValueDependentIsNotNull) != Expr::NPCK_NotNull;
}

bool globalAllocation(const FunctionDecl* fn) {
  return fn != nullptr && fn->isReplaceableGlobalAllocationFunction() &&
         fn->getDeclContext()->getRedeclContext()->isTranslationUnit();  // <new>: extern "C++"
}

const CXXNewExpr* plainNew(const Expr* e, QualType pointee, ASTContext& ctx) {
  const auto* n = dyn_cast<CXXNewExpr>(skipParens(e)->IgnoreImpCasts());
  if (n == nullptr || n->isArray() || n->getNumPlacementArgs() != 0) return nullptr;
  if (!globalAllocation(n->getOperatorNew())) return nullptr;
  // operator delete finns bara när initieringen kan kasta.
  if (n->getOperatorDelete() != nullptr && !globalAllocation(n->getOperatorDelete())) return nullptr;
  if (!ctx.hasSameUnqualifiedType(n->getAllocatedType(), pointee)) return nullptr;
  return n;
}

const MemberExpr* exchangeFrom(const Expr* e, const FieldDecl& f, const ParmVarDecl* self, ASTContext& ctx) {
  if (self == nullptr) return nullptr;
  const auto* c = dyn_cast<CallExpr>(skipParens(e)->IgnoreImpCasts());
  const FunctionDecl* fn = c != nullptr ? c->getDirectCallee() : nullptr;
  if (fn == nullptr || fn->getQualifiedNameAsString() != "std::exchange" || c->getNumArgs() != 2) return nullptr;
  if (!nullConstant(c->getArg(1)->IgnoreImplicit(), ctx)) return nullptr;
  const auto* m = dyn_cast<MemberExpr>(skipParens(c->getArg(0)));
  if (m == nullptr || m->getMemberDecl() != &f || m->isArrow()) return nullptr;
  const auto* dr = dyn_cast<DeclRefExpr>(m->getBase()->IgnoreParenImpCasts());
  return dr != nullptr && dr->getDecl() == self ? m : nullptr;
}

std::vector<const Expr*> nulledByHand(const CXXConstructorDecl& c, const Expr* init, const FieldDecl& f,
                                      const ParmVarDecl* self, ASTContext& ctx) {
  auto fromSelf = [&](const Expr* e) -> const MemberExpr* {
    const auto* m = dyn_cast<MemberExpr>(skipParens(e));
    if (m == nullptr || m->getMemberDecl() != &f || m->isArrow()) return nullptr;
    const auto* dr = dyn_cast<DeclRefExpr>(m->getBase()->IgnoreParenImpCasts());
    return dr != nullptr && dr->getDecl() == self ? m : nullptr;
  };
  if (self == nullptr) return {};
  const auto* read = dyn_cast<ImplicitCastExpr>(skipParens(init));
  if (read == nullptr || read->getCastKind() != CK_LValueToRValue) return {};
  const MemberExpr* from = fromSelf(read->getSubExpr());
  if (from == nullptr) return {};
  const auto* body = dyn_cast_or_null<CompoundStmt>(c.getBody());
  if (body == nullptr || body->body_empty()) return {};
  const auto* a = dyn_cast<BinaryOperator>(*body->body_begin());
  if (a == nullptr || a->getOpcode() != BO_Assign || !nullConstant(a->getRHS(), ctx)) return {};
  const MemberExpr* cleared = fromSelf(a->getLHS());
  if (cleared == nullptr) return {};
  return {from, cleared};
}

bool selfComparison(const Expr* c, const ParmVarDecl& o, BinaryOperatorKind op) {
  const auto* b = dyn_cast<BinaryOperator>(skipParens(c));
  if (!b || !b->isEqualityOp() || b->getOpcode() != op) return false;
  auto isThis = [](const Expr* e) { return isa<CXXThisExpr>(e->IgnoreParenImpCasts()); };
  auto isAddr = [&](const Expr* e) {
    const auto* u = dyn_cast<UnaryOperator>(e->IgnoreParenImpCasts());
    if (u == nullptr || u->getOpcode() != UO_AddrOf) return false;
    const auto* dr = dyn_cast<DeclRefExpr>(u->getSubExpr()->IgnoreParenImpCasts());
    return dr != nullptr && dr->getDecl() == &o;
  };
  return (isThis(b->getLHS()) && isAddr(b->getRHS())) || (isAddr(b->getLHS()) && isThis(b->getRHS()));
}

bool selfGuard(const Expr* c, const ParmVarDecl& o) {
  return selfComparison(c, o, BO_NE);
}

std::optional<std::string> moveAssignProblem(const CXXMethodDecl& m, const FieldDecl& f, OwningUses& uses) {
  ASTContext& ctx = f.getASTContext();
  std::string n = f.getNameAsString();
  std::string form = "the move assignment operator is not 'if (this != &o) { delete " + n + "; " + n +
                     " = std::exchange(o." + n + ", nullptr); } return *this;'";
  const ParmVarDecl* o = m.getParamDecl(0);
  const auto* body = dyn_cast_or_null<CompoundStmt>(m.getBody());
  if (o == nullptr || body == nullptr || body->size() < 2) return form;
  const auto* ret = dyn_cast<ReturnStmt>(body->body_back());
  const auto* deref = ret != nullptr && ret->getRetValue() != nullptr
                          ? dyn_cast<UnaryOperator>(ret->getRetValue()->IgnoreParenImpCasts()) : nullptr;
  if (deref == nullptr || deref->getOpcode() != UO_Deref || !isa<CXXThisExpr>(deref->getSubExpr()->IgnoreParenImpCasts()))
    return form;
  for (const Stmt* st : body->body()) {
    const auto* i = dyn_cast<IfStmt>(st);
    if (i == nullptr || i->getInit() != nullptr || i->getConditionVariable() != nullptr || i->getElse() != nullptr ||
        !selfGuard(i->getCond(), *o))
      continue;
    const auto* then = dyn_cast<CompoundStmt>(i->getThen());
    if (then == nullptr) return form;
    const Stmt* prev = nullptr;
    for (const Stmt* x : then->body()) {
      const auto* d = dyn_cast_or_null<CXXDeleteExpr>(prev);
      const auto* a = isa<Expr>(x) ? dyn_cast<BinaryOperator>(skipParens(cast<Expr>(x))) : nullptr;
      prev = x;
      if (d == nullptr || a == nullptr || a->getOpcode() != BO_Assign) continue;
      if (d->isArrayForm() || !globalAllocation(d->getOperatorDelete()) || !isThisField(d->getArgument()->IgnoreParenImpCasts(), f) ||
          !isThisField(a->getLHS(), f))
        continue;
      const MemberExpr* from = exchangeFrom(a->getRHS(), f, o, ctx);
      if (from == nullptr) continue;
      uses.sanctioned.insert(d);
      uses.sanctioned.insert(cast<MemberExpr>(d->getArgument()->IgnoreParenImpCasts()));
      uses.sanctioned.insert(cast<MemberExpr>(skipParens(a->getLHS())));
      uses.sanctioned.insert(from);
      uses.sanctioned.insert(a);
      uses.sanctioned.insert(cast<Expr>(skipParens(i->getCond())));  // vakten
      return std::nullopt;
    }
  }
  return form;
}

const Stmt* UseScan::parent(std::size_t up) const {
  std::size_t k = stack_.size();
  std::size_t seen = 0;
  while (k > 0) {
    const Stmt* p = stack_[--k];
    if (isa<ParenExpr, ExprWithCleanups>(p)) continue;
    // const läggs till (Node* -> const Node*, objektet i ett anrop av en
    // const-metod): samma objekt.
    if (const auto* c = dyn_cast<ImplicitCastExpr>(p); c != nullptr && c->getCastKind() == CK_NoOp) continue;
    if (seen++ == up) return p;
  }
  return nullptr;
}

void UseScan::walk(const Stmt* s, bool lambda, bool unevaluated) {
  if (s == nullptr || problem_) return;
  if (const auto* d = dyn_cast<DeclStmt>(s))
    for (const Decl* x : d->decls()) {
      if (isa<RecordDecl>(x)) return fail(where() + " declares a local class");  // en enum når inte f
      // 6 (granskning 2026-12-04): en uppdelning av klassen namnger f utan
      // MemberExpr i kroppen (`auto& [p] = *this;`).
      if (const auto* dd = dyn_cast<DecompositionDecl>(x)) {
        const CXXRecordDecl* of = dd->getType().getNonReferenceType()->getAsCXXRecordDecl();
        if (of != nullptr && of->getCanonicalDecl() == cast<CXXRecordDecl>(f_.getParent())->getCanonicalDecl())
          return fail(where() + " decomposes the class of " + name());
      }
    }
  if (const auto* l = dyn_cast<LambdaExpr>(s)) {
    stack_.push_back(s);
    // 8: fångstinitierarna här, kroppen en gång och som lambda.
    for (const Expr* c : l->capture_inits()) walk(c, lambda, unevaluated);
    walk(l->getBody(), true, unevaluated);
    stack_.pop_back();
    return;
  }
  if (const auto* d = dyn_cast<CXXDefaultInitExpr>(s)) {
    stack_.push_back(s);
    walk(d->getExpr(), lambda, unevaluated);
    stack_.pop_back();
    return;
  }
  if (const auto* d = dyn_cast<CXXDefaultArgExpr>(s)) {
    stack_.push_back(s);
    walk(d->getExpr(), lambda, unevaluated);
    stack_.pop_back();
    return;
  }
  bool uneval = unevaluated || isa<UnaryExprOrTypeTraitExpr, CXXTypeidExpr, CXXNoexceptExpr>(s);
  if (const auto* m = dyn_cast<MemberExpr>(s); m != nullptr && m->getMemberDecl() == &f_) use(m, lambda, uneval);
  if (const auto* r = dyn_cast<DeclRefExpr>(s); r != nullptr && r->getDecl() == &f_)
    fail(name() + " is named as a member pointer in " + where());
  stack_.push_back(s);
  for (const Stmt* c : s->children()) walk(c, lambda, uneval);
  stack_.pop_back();
}

void UseScan::use(const MemberExpr* m, bool lambda, bool unevaluated) {
  if (uses_.sanctioned.contains(m)) return;
  std::string other = name() + " is used in " + where() + " other than as a test, a comparison with nullptr, *" +
                      f_.getNameAsString() + " or " + f_.getNameAsString() + "->";
  if (lambda) return fail(name() + " is used in a lambda in " + where());
  if (unevaluated) return fail(name() + " is used in an unevaluated operand in " + where());
  if (!isThisField(m, f_)) return fail(name() + " is used through another object than this in " + where());
  const auto* read = dyn_cast_or_null<ImplicitCastExpr>(parent(0));
  if (read == nullptr || read->getCastKind() != CK_LValueToRValue) return fail(other);
  const Stmt* p = parent(1);
  if (p == nullptr) return fail(other);
  if (const auto* d = dyn_cast<CXXDeleteExpr>(p)) {
    if (!isa<CXXDestructorDecl>(method_))
      return fail("'delete " + f_.getNameAsString() + "' outside the destructor, in " + where());
    if (d->isArrayForm() || !globalAllocation(d->getOperatorDelete()))
      return fail(where() + " deletes " + name() + " other than with the global operator delete");
    // 3: deletes egen förälder, förbi parenteser runt operanden.
    std::size_t at = stack_.size();
    while (at > 0 && stack_[at - 1] != d) --at;
    if (at < 2 || stack_[at - 2] != method_->getBody())
      return fail("'delete " + f_.getNameAsString() + "' is nested in another statement in " + where());
    uses_.sanctioned.insert(d);
    ++deletes;
    return;
  }
  if (isa<CXXDestructorDecl>(method_)) return fail(name() + " is used in " + where() + " other than by delete");
  if (const auto* c = dyn_cast<ImplicitCastExpr>(p); c != nullptr && c->getCastKind() == CK_PointerToBoolean) return;
  if (const auto* b = dyn_cast<BinaryOperator>(p); b != nullptr && b->isEqualityOp()) {
    const Expr* o = skipParens(b->getLHS()) == read ? b->getRHS() : b->getLHS();
    if (nullConstant(o, ctx_)) return;
    return fail(other);
  }
  const Expr* deref = nullptr;
  if (const auto* a = dyn_cast<MemberExpr>(p); a != nullptr && a->isArrow()) deref = a;
  if (const auto* u = dyn_cast<UnaryOperator>(p); u != nullptr && u->getOpcode() == UO_Deref) deref = u;
  if (deref == nullptr) return fail(other);
  escapeAt_ = 1;
  if (method_->isConst() && !readOnly(deref, 1)) {
    std::optional<std::string> how = handsOut(escapeAt_);
    // `const T& operator*() const { return *f; }`: the result borrows
    // what f owns, as the result of a non-const method does; the
    // caller's loans follow it (STN-89 for std::unique_ptr).
    if (how && *how == "returns a reference into" && method_->getReturnType()->isReferenceType() &&
        method_->getReturnType().getNonReferenceType().isConstQualified())
      return;
    if (how && !how->starts_with("writes"))
      return fail(where() + " " + *how + " what " + name() + " owns, which an owning field does not allow");
    return fail(where() + " is const but may change what " + name() + " owns");
  }
}

std::optional<std::string> UseScan::handsOut(std::size_t level) const {
  for (std::size_t up = level + 1;; ++up) {
    const Stmt* p = parent(up);
    if (p == nullptr) return std::nullopt;
    if (isa<ParenExpr>(p)) continue;
    if (const auto* c = dyn_cast<ImplicitCastExpr>(p); c != nullptr && c->getCastKind() != CK_LValueToRValue) continue;
    if (const auto* m = dyn_cast<MemberExpr>(p); m != nullptr && !m->isArrow() && isa<FieldDecl>(m->getMemberDecl()))
      continue;
    // 5 (granskning 2026-12-04): ?: och komma lämnar vidare samma lån.
    if (isa<AbstractConditionalOperator>(p)) continue;
    if (const auto* b = dyn_cast<BinaryOperator>(p); b != nullptr && b->getOpcode() == BO_Comma) continue;
    if (const auto* b = dyn_cast<BinaryOperator>(p); b != nullptr && b->isAssignmentOp())
      return std::string("writes through a reference into");
    if (const auto* u = dyn_cast<UnaryOperator>(p); u != nullptr && u->isIncrementDecrementOp())
      return std::string("writes through a reference into");
    if (isa<ReturnStmt>(p)) return std::string("returns a reference into");
    if (const auto* u = dyn_cast<UnaryOperator>(p); u != nullptr && u->getOpcode() == UO_AddrOf)
      return std::string("takes the address of");
    if (isa<DeclStmt>(p)) return std::string("binds a reference to");
    if (isa<CallExpr, CXXConstructExpr>(p)) return std::string("passes a reference to");
    return std::nullopt;
  }
}

bool UseScan::constCall(const CXXMethodDecl& md, std::size_t level) const {
  if (!md.isConst() || !isa_and_nonnull<CXXMemberCallExpr>(parent(level))) return false;
  QualType rt = md.getReturnType();
  if (rt->isVoidType() || rt->isArithmeticType() || rt->isEnumeralType()) return true;
  if (!handsOut(level)) return true;
  escapeAt_ = level;  // resultatet lämnas ut, inte objektet
  return false;
}

bool UseScan::readOnly(const Expr* x, std::size_t level) const {
  if (const auto* a = dyn_cast<MemberExpr>(x); a != nullptr && isa<CXXMethodDecl>(a->getMemberDecl()))
    return constCall(*cast<CXXMethodDecl>(a->getMemberDecl()), level + 1);
  for (std::size_t up = level + 1;; ++up) {
    const Stmt* p = parent(up);
    if (p == nullptr) return false;
    if (const auto* m = dyn_cast<MemberExpr>(p); m != nullptr && !m->isArrow()) {
      if (isa<FieldDecl>(m->getMemberDecl())) continue;
      if (const auto* md = dyn_cast<CXXMethodDecl>(m->getMemberDecl())) return constCall(*md, up + 1);
      return false;
    }
    // `p_ ? *p_ : d`: a branch of ?: is used as the whole expression is
    // (a value read, or a reference handed out, which handsOut sees).
    if (const auto* q = dyn_cast<AbstractConditionalOperator>(p);
        q != nullptr && skipParens(q->getCond()) != skipParens(cast<Expr>(parent(up - 1))))
      continue;
    if (const auto* c = dyn_cast<ImplicitCastExpr>(p)) {
      if (c->getCastKind() == CK_LValueToRValue) return true;
      // A trivial copy can bind its source to const T& without
      // exporting a reference or running a user-defined constructor.
      if (c->getCastKind() != CK_NoOp) return false;
      p = parent(up + 1);
    }
    if (const auto* copy = dyn_cast_or_null<CXXConstructExpr>(p)) {
      const auto* ctor = copy->getConstructor();
      return ctor->isCopyConstructor() && ctor->isTrivial() && copy->getNumArgs() == 1 &&
             ctx_.hasSameUnqualifiedType(copy->getType(), x->getType());
    }
    return false;
  }
}

}  // namespace owning_detail

std::optional<std::string> ownerStructureProblem(const clang::FieldDecl& f) {
  using namespace clang;
  using namespace owning_detail;
  ASTContext& ctx = f.getASTContext();
  const auto* pt = f.getType().getCanonicalType()->getAs<PointerType>();
  if (pt == nullptr) return "not a pointer";
  QualType pointee = pt->getPointeeType();
  if (pointee->isArrayType() || pointee->isFunctionType() || pointee->isVoidType() || pointee->isPointerType())
    return "it points to " + pointee.getAsString();
  const auto* rd = dyn_cast<CXXRecordDecl>(f.getParent());
  if (rd == nullptr || !rd->hasDefinition()) return "its class is incomplete";
  rd = rd->getDefinition();
  std::string n = "'" + f.getNameAsString() + "'";
  if (f.getAccess() != AS_private) return n + " is not private";
  if (f.isMutable()) return n + " is mutable";
  if (rd->isUnion()) return "its class is a union";
  if (f.getType().isVolatileQualified()) return n + " is volatile";
  if (rd->isDependentContext() || rd->isLocalClass())
    return "its class is dependent or local";
  // A concrete specialization must expose the whole ownership protocol.
  // Static initializers and default arguments can be instantiated later,
  // outside the method bodies checked by the owner proof.
  if (isa<ClassTemplateSpecializationDecl>(rd)) {
    for (const Decl* d : rd->decls())
      if (isa<VarDecl>(d)) return "owner specialization has a static data member";
    for (const auto* field : rd->fields())
      if (field->hasInClassInitializer() && !field->getInClassInitializer())
        return "missing specialized member initializer";
    for (const auto* method : rd->methods())
      for (const auto* param : method->parameters())
        if (param->hasDefaultArg()) return "owner specialization has a default argument";
  }
  if (!rd->friends().empty()) return "its class has friends";
  if (const Expr* init = f.getInClassInitializer(); init != nullptr && !nullConstant(init, ctx))
    return n + " has a default member initializer other than nullptr";

  for (const Decl* d : rd->decls()) {
    if (const auto* nested = dyn_cast<CXXRecordDecl>(d); nested != nullptr && !nested->isInjectedClassName())
      return "its class has a nested class";
    if (isa<FunctionTemplateDecl, ClassTemplateDecl, VarTemplateDecl>(d)) return "its class has a member template";
    // 7 (granskning 2026-12-04): en statisk medlem kan publicera &C::f.
    if (const auto* v = dyn_cast<VarDecl>(d); v != nullptr && mentionsField(v->getInit(), f))
      return n + " is named in the initializer of the static member '" + v->getNameAsString() + "'";
  }
  for (const CXXMethodDecl* m : rd->methods())
    for (const ParmVarDecl* p : m->parameters())
      if (p->hasDefaultArg() && !p->hasUninstantiatedDefaultArg() && !p->hasUnparsedDefaultArg() &&
          mentionsField(p->getDefaultArg(), f))
        return n + " is named in a default argument of '" + m->getNameAsString() + "'";

  // Specialmedlemmar (e).
  bool moveDeclared = rd->hasUserDeclaredMoveConstructor() || rd->hasUserDeclaredMoveAssignment();
  if (rd->needsImplicitCopyConstructor() && !moveDeclared) return "its class is copyable (copy constructor)";
  if (rd->needsImplicitCopyAssignment() && !moveDeclared) return "its class is copyable (copy assignment)";
  if (rd->needsImplicitDefaultConstructor()) return "its class has an implicit default constructor";
  const CXXDestructorDecl* dtor = rd->getDestructor();
  if (dtor == nullptr || !dtor->isUserProvided()) return "no user-provided destructor deletes " + n;

  return std::nullopt;
}

}  // namespace pork
