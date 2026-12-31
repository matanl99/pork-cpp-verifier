#include "ConditionWait.hpp"
#include "LockRegions.hpp"
#include "TypeRules.hpp"
#include "Checker.hpp"
#include <clang/AST/ParentMapContext.h>

namespace pork {
namespace {
using namespace clang;
using namespace localcheck;

// A conditional Stone verdict for a callback does not establish that
// the callback is lock-free. Preserve indirect calls in ordinary helpers
// even when their targets have no entry in the ordinary call graph.
bool unknownTarget(const FunctionDecl& f) {
  const auto* m = dyn_cast<CXXMethodDecl>(&f);
  return m && ((m->isVirtual() && !m->hasAttr<FinalAttr>() && !m->getParent()->hasAttr<FinalAttr>()) ||
               m->getParent()->getQualifiedNameAsString() == "std::function");
}

class HelperEffects : public DynamicRecursiveASTVisitor {
 public:
  LockHazard effect = LockHazard::indirect;
  bool VisitCXXConstructExpr(CXXConstructExpr* ctor) override {
    if (!waitsForThread(*ctor)) return true;
    effect = LockHazard::thread;
    return false;
  }
  bool VisitCallExpr(CallExpr* call) override {
    if (waitsForThread(*call)) {
      effect = LockHazard::thread;
      return false;
    }
    const auto* f = call->getDirectCallee();
    if (!f) return isa<CXXPseudoDestructorExpr>(call->getCallee()->IgnoreParenImpCasts());
    if (unknownTarget(*f)) return false;
    scan_.from(*f);
    return !scan_.hasIndirectCall();
  }

 private:
  UserCodeScan scan_;
};

// A guard has exactly one lexical owner. Returning or unwinding past its
// block destroys it. A private helper borrows its caller's lock on both exits.
struct LockRegion {
  std::string failure;
  LockHazard failureWhenHeld = LockHazard::none;
  bool requiresLock = false, acquires = false;
  std::set<std::string> heldCalls;
};

// A writable reference to a view may rebind the caller's view. Admit
// observations of the view, but reject assignments and unknown uses.
bool observesView(const DeclRefExpr& use, ASTContext& ctx) {
  const Expr* current = &use;
  for (;;) {
    auto parents = ctx.getParents(*current);
    // Clang can report both the initializer list and its argument's
    // implicit conversion as parents. Follow the actual conversion.
    if (parents.empty()) return false;
    const auto* parent = parents[0].get<Expr>();
    if (parents.size() == 2) {
      const auto* other = parents[1].get<Expr>();
      if (isa_and_nonnull<InitListExpr>(parent)) std::swap(parent, other);
      const auto* list = dyn_cast_or_null<InitListExpr>(other);
      if (!list || list->getNumInits() != 1 || list->getInit(0) != parent) return false;
    } else if (parents.size() != 1) return false;
    if (!parent) return false;
    // Clang qualifies the source view as const when binding a const
    // reference, including the input of a copy constructor or assignment.
    // Check the binding itself, independently of the enclosing syntax.
    if (const auto* cast = dyn_cast<ImplicitCastExpr>(parent))
      return cast->getCastKind() == CK_NoOp && cast->isLValue() &&
             cast->getType().isConstQualified() &&
             ctx.hasSameUnqualifiedType(cast->getType(), use.getType());
    if (const auto* member = dyn_cast<MemberExpr>(parent)) {
      const auto* method = dyn_cast<CXXMethodDecl>(member->getMemberDecl());
      return method && method->isConst() && member->getBase() == current;
    }
    if (const auto* op = dyn_cast<CXXOperatorCallExpr>(parent)) {
      const auto* method = dyn_cast_or_null<CXXMethodDecl>(op->getDirectCallee());
      return method && method->isConst() && op->getNumArgs() && op->getArg(0) == current;
    }
    if (!isa<ParenExpr>(parent)) return false;
    current = parent;
  }
}

bool inputUse(const DeclRefExpr& use, QualType type, ASTContext& ctx) {
  const auto value = type.getNonReferenceType();
  // A scalar element cannot hold a loan. Do not extend this to a
  // pointer to a pointer or a record containing mutable loan fields.
  if (value->isPointerType())
    return !type->isReferenceType() && value->getPointeeType()->isArithmeticType();
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(value->getAsCXXRecordDecl());
  if (!spec) return false;
  const auto name = view_detail::viewName(*spec);
  if (name != "std::span" && name != "std::basic_string_view") return false;
  const auto element = spec->getTemplateArgs()[0].getAsType();
  if (!element.isConstQualified() && !element->isArithmeticType()) return false;
  return !type->isReferenceType() || value.isConstQualified() || observesView(use, ctx);
}

class RegionWalk : public DynamicRecursiveASTVisitor {
 public:
  RegionWalk(const CXXMethodDecl& method, const FieldDecl& mutex, TypeRules& types, LockRegion& result)
      : method_(method), mutex_(mutex), types_(types), result_(result) {
    exclusive_ = isa<CXXConstructorDecl, CXXDestructorDecl>(method);
    ShouldVisitImplicitCode = true;
    ShouldVisitLambdaBody = true;
  }

  bool dataTraverseStmtPre(Stmt* s) override {
    if (const auto* block = dyn_cast<CompoundStmt>(s)) {
      for (const auto* child : block->body())
        if (const auto* guard = regionGuard(child, mutex_))
          guards_[child] = {guard, block};
    }
    if (auto it = guards_.find(s); it != guards_.end()) {
      if (exclusive_ || held()) return fail("nested acquisition");
      const auto* v = it->second.first;
      if (!v->hasLocalStorage()) return fail("nonlocal guard");
      result_.acquires = true;
      scope_ = it->second.second;
      locks_.emplace(v, s);
      return false;  // the checked initializer is the only permitted use of the mutex
    }
    if (isa<GotoStmt, IndirectGotoStmt, CoroutineBodyStmt>(s))
      return fail("unsupported control flow");
    return true;
  }
  bool dataTraverseStmtPost(Stmt* s) override {
    if (s == scope_) {
      scope_ = nullptr;
      locals_.clear();
    }
    return true;
  }

  bool VisitVarDecl(VarDecl* v) override {
    if (v->hasLocalStorage()) {
      if (held()) locals_.insert(v);
      // VisitVarDecl precedes the initializer. Report a thread start
      // before any indirect library calls made during its destruction.
      if (const auto* init = v->getInit(); init && waitsForThread(*init->IgnoreImplicit()))
        if (!hazard(LockHazard::thread)) return false;
      // A local declared after the guard is destroyed before it, on
      // both return and unwind. Earlier locals outlive the guard.
      const auto type = method_.getASTContext().getBaseElementType(v->getType());
      if (const auto* rd = type->getAsCXXRecordDecl(); rd && rd->hasDefinition() &&
          !rd->getDefinition()->hasTrivialDestructor() && !type->isReferenceType())
        if (const auto* dtor = rd->getDefinition()->getDestructor()) record(*dtor);
    }
    return true;
  }
  bool VisitCXXBindTemporaryExpr(CXXBindTemporaryExpr* e) override {
    record(*e->getTemporary()->getDestructor());
    return true;
  }
  bool VisitDeclRefExpr(DeclRefExpr* e) override {
    const auto* v = dyn_cast<VarDecl>(e->getDecl());
    if (!v) return true;
    if (locks_.contains(v) && !waitGuards_.contains(e)) return fail("guard used explicitly");
    // A borrow stored outside the block could survive guard destruction.
    // Keep borrow carriers local. Scalar copies may cross the boundary.
    if (held() && !locals_.contains(v)) {
      const auto type = v->getType();
      if (isa<ParmVarDecl>(v)) {
        const auto value = type.getNonReferenceType();
        if (borrowed(value) && !value->isFunctionPointerType() &&
            !inputUse(*e, type, method_.getASTContext()))
          return fail("potential output loan");
      } else if (borrowed(type)) {
        return fail("outer loan in locked region");
      }
    }
    return true;
  }
  bool VisitMemberExpr(MemberExpr* e) override {
    if (const auto* self = dyn_cast<CXXThisExpr>(e->getBase()->IgnoreParenImpCasts()))
      receivers_.insert(self);
    const auto* f = dyn_cast<FieldDecl>(e->getMemberDecl());
    if (!f || f->getParent()->getCanonicalDecl() != mutex_.getParent()->getCanonicalDecl()) return true;
    if (f == &mutex_) return fail("uncontrolled mutex use");
    if (notified_.contains(e)) return true;  // STN-266: notify without the lock
    if (!isa<CXXThisExpr>(e->getBase()->IgnoreParenImpCasts()))
      return fail("reaches field '" + f->getNameAsString() + "' of another " +
        method_.getParent()->getNameAsString() + ", whose lock it does not hold");
    return exclusive_ || held() || fail("unlocked field access");
  }
  bool VisitCXXThisExpr(CXXThisExpr* e) override {
    return exclusive_ || receivers_.contains(e) || fail("untracked this alias");
  }
  bool VisitCXXThrowExpr(CXXThrowExpr* e) override {
    if (held() && e->getSubExpr() && borrowed(e->getSubExpr()->getType()))
      return fail("borrowed exception");
    return true;
  }
  bool VisitLambdaExpr(LambdaExpr* e) override {
    if (predicates_.contains(e)) return true;  // STN-266: checked at the wait
    for (const auto& capture : e->captures())
      if (capture.capturesThis()) return fail("lambda captures this, which could leave the lock");
    return true;
  }
  bool VisitCallExpr(CallExpr* c) override {
    if (const auto* cv = conditions::conditionMember(*c)) return condition(*c, *cv);
    const auto* f = c->getDirectCallee();
    if (!f) return hazard(LockHazard::indirect);
    const auto* m = dyn_cast<CXXMethodDecl>(f);
    if (m && !m->isStatic() && m->getParent()->getCanonicalDecl() == method_.getParent()->getCanonicalDecl() &&
        m->getAccess() == AS_private) {
      const auto* call = dyn_cast<CXXMemberCallExpr>(c);
      if ((!held() && !exclusive_) || !call || !call->getImplicitObjectArgument() ||
          !isa<CXXThisExpr>(call->getImplicitObjectArgument()->IgnoreParenImpCasts()))
        return fail("calls private helper '" + m->getNameAsString() + "' without the receiver's lock");
    }
    if (waitsForThread(*c) && !hazard(LockHazard::thread)) return false;
    if (unknownTarget(*f)) return hazard(LockHazard::indirect);
    // A local closure need not have its own entry in the ordinary call
    // graph. Check its body in the lock state at the call site as well.
    if (m && m->getParent()->isLambda() && m->getOverloadedOperator() == OO_Call)
      return invokeLambda(*m);
    record(*f);
    return true;
  }
  bool VisitCXXConstructExpr(CXXConstructExpr* c) override {
    if (waitsForThread(*c) && !hazard(LockHazard::thread)) return false;
    record(*c->getConstructor());
    return true;
  }
  const GuardMap& guards() const { return locks_; }
  bool borrowed(QualType t) {
    return t->isReferenceType() || t->isPointerType() || types_.borrows(t);
  }

 private:
  bool held() const { return scope_ || result_.requiresLock; }
  bool hazard(LockHazard effect) {
    if (held()) return fail(effect == LockHazard::thread ? "thread operation under lock" : "indirect call under lock");
    if (result_.failureWhenHeld == LockHazard::none) result_.failureWhenHeld = effect;
    return true;
  }
  bool fail(const std::string& reason) {
    if (result_.failure.empty()) result_.failure = reason;
    return false;
  }
  bool invokeLambda(const CXXMethodDecl& op) {
    if (!op.hasBody() || !activeLambdas_.insert(&op).second)
      return hazard(LockHazard::indirect);
    const bool ok = TraverseStmt(op.getBody());
    activeLambdas_.erase(&op);
    return ok;
  }
  void record(const FunctionDecl& f) {
    // STN-67/68: library wrappers may destroy user-defined elements.
    // Use separate scans so an earlier unlocked call cannot hide a locked one.
    auto& scan = held() ? lockedCode_ : unlockedCode_;
    for (const auto* user : scan.from(f)) {
      const auto* op = dyn_cast<CXXMethodDecl>(user);
      if (op && op->getParent()->isLambda() && op->getOverloadedOperator() == OO_Call) {
        if (!invokeLambda(*op)) return;
      } else if (held()) {
        result_.heldCalls.insert(usrOf(*user));
      }
    }
    if (scan.hasIndirectCall()) hazard(LockHazard::indirect);
  }
  // STN-266: notify_one and notify_all, with or without the lock, and the
  // one form of wait. The guard argument, the predicate and the receiver
  // field are let through when their visits come.
  bool condition(const CallExpr& c, const CXXMethodDecl& m) {
    const auto* call = dyn_cast<CXXMemberCallExpr>(&c);
    const FieldDecl* field = call ? conditions::receiverField(*call) : nullptr;
    if (field == nullptr || field->getParent()->getCanonicalDecl() != mutex_.getParent()->getCanonicalDecl())
      return fail("uses a std::condition_variable that is not a field of *this (STN-266)");
    const std::string name = field->getNameAsString();
    if (auto r = conditions::memberReason(*call, m, name)) return fail(*r);
    const auto* object = cast<MemberExpr>(call->getImplicitObjectArgument()->IgnoreParenImpCasts());
    if (m.getNameAsString() != "wait") {
      notified_.insert(object);
      return true;
    }
    if (exclusive_ || result_.requiresLock || !scope_)
      return fail("waits on '" + name + "' outside a public member function that holds the lock (STN-266)");
    const VarDecl* guard = conditions::waitGuard(*call);
    auto lock = guard ? locks_.find(guard) : locks_.end();
    if (lock == locks_.end())
      return fail("waits on '" + name + "' with a lock that is not a guard of the mutex of *this (STN-266)");
    const auto* spec = cast<ClassTemplateSpecializationDecl>(guard->getType().getCanonicalType()->getAsCXXRecordDecl());
    if (spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::unique_lock")
      return fail("waits on '" + name + "' with a guard that is not a std::unique_lock (STN-266)");
    if (!statement(*call))
      return fail("waits on '" + name + "' inside an expression: only as a statement of its own (STN-266)");
    const LambdaExpr* pred = conditions::lambdaArgument(call->getArg(1));
    if (auto r = predicateReason(*pred, name)) return fail(*r);
    waitGuards_.insert(cast<DeclRefExpr>(call->getArg(0)->IgnoreParenImpCasts()));
    predicates_.insert(pred);
    // The capture of this (`[this]`) is the one alias of the receiver the
    // predicate makes.
    for (const Expr* init : pred->capture_inits())
      if (const auto* self = init ? dyn_cast<CXXThisExpr>(init->IgnoreParenImpCasts()) : nullptr)
        receivers_.insert(self);
    return true;
  }
  // The wait is an expression statement of a block.
  bool statement(const Expr& e) {
    auto parents = method_.getASTContext().getParents(e);
    while (parents.size() == 1 && parents[0].get<ExprWithCleanups>() != nullptr)
      parents = method_.getASTContext().getParents(*parents[0].get<ExprWithCleanups>());
    return parents.size() == 1 && parents[0].get<CompoundStmt>() != nullptr;
  }
  // The predicate captures only this, and its body is one return of an
  // expression that writes nothing and calls only const members.
  std::optional<std::string> predicateReason(const LambdaExpr& l, const std::string& name) {
    const std::string pred = "the predicate of the wait on '" + name + "'";
    for (const auto& capture : l.captures())
      if (!capture.capturesThis() || capture.getCaptureKind() != LCK_This)
        return pred + " captures more than this (STN-266)";
    const CompoundStmt* body = l.getCompoundStmtBody();
    const auto* ret = body && body->size() == 1 ? dyn_cast<ReturnStmt>(body->body_front()) : nullptr;
    if (ret == nullptr || ret->getRetValue() == nullptr)
      return pred + " is not one return statement (STN-266)";
    std::optional<std::string> why;
    auto visit = [&](auto&& self, const Stmt* s) -> void {
      if (s == nullptr || why) return;
      if (const auto* b = dyn_cast<BinaryOperator>(s); b && b->isAssignmentOp())
        why = pred + " writes (STN-266)";
      else if (const auto* u = dyn_cast<UnaryOperator>(s); u && u->isIncrementDecrementOp())
        why = pred + " writes (STN-266)";
      else if (const auto* c = dyn_cast<CallExpr>(s)) {
        const auto* m = dyn_cast_or_null<CXXMethodDecl>(c->getDirectCallee());
        if (m == nullptr || !m->isConst() || m->getParent()->getCanonicalDecl() == mutex_.getParent()->getCanonicalDecl())
          why = pred + " calls '" + (c->getDirectCallee() ? c->getDirectCallee()->getNameAsString() : std::string("?")) +
                "': only const members of the fields' types (STN-266)";
      } else if (isa<LambdaExpr, CXXThrowExpr>(s))
        why = pred + " is not one expression that reads fields (STN-266)";
      for (const Stmt* child : s->children()) self(self, child);
    };
    visit(visit, ret->getRetValue());
    return why;
  }
  std::set<const DeclRefExpr*> waitGuards_;
  std::set<const LambdaExpr*> predicates_;
  std::set<const MemberExpr*> notified_;
  bool exclusive_ = false;
  const CXXMethodDecl& method_;
  const FieldDecl& mutex_;
  TypeRules& types_;
  LockRegion& result_;
  UserCodeScan lockedCode_{UserCodeScan::Lambdas::ReportCalls};
  UserCodeScan unlockedCode_{UserCodeScan::Lambdas::ReportCalls};
  std::set<const CXXMethodDecl*> activeLambdas_;
  const CompoundStmt* scope_ = nullptr;
  std::map<const Stmt*, std::pair<const VarDecl*, const CompoundStmt*>> guards_;
  std::set<const CXXThisExpr*> receivers_;
  std::map<const VarDecl*, const Stmt*> locks_;
  std::set<const VarDecl*> locals_;
};
}  // namespace

GuardMap regionGuards(const FunctionDecl& fd) {
  GuardMap guards;
  const auto* m = dyn_cast<CXXMethodDecl>(&fd);
  const auto* mutex = m ? selfLockingMutexOf(*m->getParent()) : nullptr;
  if (!mutex) return guards;
  auto visit = [&](auto&& recurse, const Stmt* s) -> void {
    if (!s || isa<LambdaExpr>(s)) return;
    if (const auto* block = dyn_cast<CompoundStmt>(s))
      for (const auto* child : block->body())
        if (const auto* v = regionGuard(child, *mutex)) guards.emplace(v, child);
    for (const auto* child : s->children()) recurse(recurse, child);
  };
  visit(visit, fd.getBody());
  return guards;
}

Reason inspectLocks(const FunctionDecl& fd, TypeRules& types, Checker& checker, FunctionFacts* facts) {
  if (!fd.hasBody()) return std::nullopt;
  const auto* m = dyn_cast<CXXMethodDecl>(&fd);
  const auto* mutex = m ? selfLockingMutexOf(*m->getParent()) : nullptr;
  if (!mutex) {
    if (facts) {
      HelperEffects calls;
      if (!calls.TraverseStmt(fd.getBody())) facts->failureWhenHeld = calls.effect;
    }
    return std::nullopt;
  }
  LockRegion r;
  const bool special = isa<CXXConstructorDecl, CXXDestructorDecl>(m);
  r.requiresLock = !special && !m->isStatic() && m->getAccess() == AS_private;
  RegionWalk walk(*m, *mutex, types, r);
  const auto t = m->getReturnType();
  // Returning to a caller that still holds this lock does not end
  // the loan. The caller checks its lifetime at guard destruction.
  const bool internalRef = r.requiresLock && t->isLValueReferenceType();
  if (!special && !m->isStatic() && !internalRef && !t->isVoidType() && (walk.borrowed(t) || !types.isValueType(t)))
    return "returns " + types.typeName(t) + ": only values leave the lock (STN-238)";
  if (const auto* ctor = dyn_cast<CXXConstructorDecl>(m))
    for (const auto* init : ctor->inits())
      if (!walk.TraverseStmt(init->getInit())) break;
  if (r.failure.empty()) walk.TraverseStmt(m->getBody());
  if (!r.failure.empty())
    return r.failure.ends_with("(STN-266)") ? r.failure : r.failure + " (STN-238)";
  for (const auto& [guard, stmt] : walk.guards()) {
    checker.allowSelfLock(guard);
    const auto* spec = cast<ClassTemplateSpecializationDecl>(guard->getType().getCanonicalType()->getAsCXXRecordDecl());
    types.assume(spec->getSpecializedTemplate()->getQualifiedNameAsString());
  }
  if (facts) {
    facts->requiresLock = r.requiresLock;
    if (r.acquires || r.requiresLock) facts->locks = m->getParent()->getQualifiedNameAsString();
    facts->heldCalls = std::move(r.heldCalls);
    facts->failureWhenHeld = r.failureWhenHeld;
  }
  return std::nullopt;
}
}  // namespace pork
