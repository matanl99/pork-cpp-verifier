#include "LockRegions.hpp"
#include "TypeRules.hpp"
#include "Checker.hpp"
#include "LoanChecker.hpp"

#include <llvm/Support/raw_ostream.h>

namespace pork {
namespace {
using namespace clang;
using namespace localcheck;

// A conditional Stone verdict for a callback does not establish that
// the callback is lock-free. Preserve indirect calls in ordinary helpers
// even when their targets have no entry in the ordinary call graph.
class IndirectCalls : public DynamicRecursiveASTVisitor {
 public:
  explicit IndirectCalls(const SourceManager& sm) : scan_(sm) {}
  bool VisitCallExpr(CallExpr* call) override {
    const auto* f = call->getDirectCallee();
    if (!f) return isa<CXXPseudoDestructorExpr>(call->getCallee()->IgnoreParenImpCasts());
    scan_.from(*f);
    return !scan_.hasIndirectCall();
  }

 private:
  UserCodeScan scan_;
};

// A guard has exactly one lexical owner. Returning or unwinding past its
// block destroys it. A private helper borrows its caller's lock on both exits.
class RegionWalk : public DynamicRecursiveASTVisitor {
 public:
  RegionWalk(const CXXMethodDecl& method, const FieldDecl& mutex, TypeRules& types, LockRegion& result)
      : method_(method), mutex_(mutex), types_(types), result_(result) {
    ShouldVisitImplicitCode = true;
    ShouldVisitLambdaBody = true;
  }

  bool dataTraverseStmtPre(Stmt* s) override {
    if (const auto* block = dyn_cast<CompoundStmt>(s)) {
      for (const auto* child : block->body())
        if (const auto* guard = regionGuard(child, mutex_, true))
          guards_[child] = {guard, block};
    }
    if (auto it = guards_.find(s); it != guards_.end()) {
      if (held()) return fail("nested acquisition");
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
        if (!hazard("thread operation under lock")) return false;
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
    if (locks_.contains(v)) return fail("guard used explicitly");
    // A borrow stored outside the block could survive guard destruction.
    // Keep borrow carriers local. Scalar copies may cross the boundary.
    if (held() && !locals_.contains(v)) {
      const auto type = v->getType();
      if (isa<ParmVarDecl>(v)) {
        const auto value = type.getNonReferenceType();
        // Top-level const cannot protect an indirect store or a mutable
        // field. A read-only view may be passed by value or const reference.
        const auto* rd = value->getAsCXXRecordDecl();
        const bool inputView = (!type->isReferenceType() || value.isConstQualified()) &&
            (constSpanSpec(value) || (rd && view_detail::viewName(*rd) == "std::basic_string_view"));
        if (!inputView && borrowed(value) && !value->isFunctionPointerType())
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
    if (!isa<CXXThisExpr>(e->getBase()->IgnoreParenImpCasts())) return fail("foreign receiver");
    return held() || fail("unlocked field access");
  }
  bool VisitCXXThisExpr(CXXThisExpr* e) override {
    return receivers_.contains(e) || fail("untracked this alias");
  }
  bool VisitCXXThrowExpr(CXXThrowExpr* e) override {
    if (held() && e->getSubExpr() && borrowed(e->getSubExpr()->getType()))
      return fail("borrowed exception");
    return true;
  }
  bool VisitLambdaExpr(LambdaExpr* e) override {
    for (const auto& capture : e->captures())
      if (capture.capturesThis()) return fail("lambda captures this");
    return true;
  }
  bool VisitCallExpr(CallExpr* c) override {
    const auto* f = c->getDirectCallee();
    if (!f) return hazard("indirect call under lock");
    const auto* m = dyn_cast<CXXMethodDecl>(f);
    if (m && !m->isStatic() && m->getParent()->getCanonicalDecl() == method_.getParent()->getCanonicalDecl() &&
        m->getAccess() == AS_private) {
      const auto* call = dyn_cast<CXXMemberCallExpr>(c);
      if (!held() || !call || !call->getImplicitObjectArgument() ||
          !isa<CXXThisExpr>(call->getImplicitObjectArgument()->IgnoreParenImpCasts()))
        return fail("private helper requires this lock");
    }
    if (waitsForThread(*c) && !hazard("thread operation under lock")) return false;
    if (m && ((m->isVirtual() && !m->hasAttr<FinalAttr>() && !m->getParent()->hasAttr<FinalAttr>()) ||
              m->getParent()->getQualifiedNameAsString() == "std::function"))
      return hazard("indirect call under lock");
    // A local closure need not have its own entry in the ordinary call
    // graph. Check its body in the lock state at the call site as well.
    if (m && m->getParent()->isLambda() && m->getOverloadedOperator() == OO_Call)
      return invokeLambda(*m);
    record(*f);
    return true;
  }
  bool VisitCXXConstructExpr(CXXConstructExpr* c) override {
    if (waitsForThread(*c) && !hazard("thread operation under lock")) return false;
    record(*c->getConstructor());
    return true;
  }
  Reason checkLoans(const LoanOptions& options) const {
    if (locks_.empty()) return std::nullopt;
    LoanContext::Impl context{options.summaries, {}, {}};
    context.imports = options.imports;
    context.localOwners = options.localOwners;
    context.regionGuards = &locks_;
    return context.run(method_);
  }
  bool borrowed(QualType t) {
    return t->isReferenceType() || t->isPointerType() || types_.borrows(t);
  }

 private:
  bool held() const { return scope_ || result_.requiresLock; }
  bool hazard(const char* reason) {
    if (held()) return fail(reason);
    if (result_.failureWhenHeld.empty()) result_.failureWhenHeld = reason;
    return true;
  }
  bool fail(const char* reason) {
    if (result_.failure.empty()) result_.failure = reason;
    return false;
  }
  bool invokeLambda(const CXXMethodDecl& op) {
    if (!op.hasBody() || !activeLambdas_.insert(&op).second)
      return hazard("unknown lambda under lock");
    const bool ok = TraverseStmt(op.getBody());
    activeLambdas_.erase(&op);
    return ok;
  }
  void record(const FunctionDecl& f) {
    // STN-67/68: library wrappers may destroy user-defined elements.
    // Use separate scans so an earlier unlocked call cannot hide a locked one.
    auto& calls = held() ? result_.heldCalls : result_.otherCalls;
    auto& scan = held() ? lockedCode_ : unlockedCode_;
    for (const auto* user : scan.from(f)) {
      const auto* op = dyn_cast<CXXMethodDecl>(user);
      if (op && op->getParent()->isLambda() && op->getOverloadedOperator() == OO_Call) {
        if (!invokeLambda(*op)) return;
      } else {
        calls.insert(usrOf(*user));
      }
    }
    if (scan.hasIndirectCall()) hazard("indirect call under lock");
  }
  const CXXMethodDecl& method_;
  const FieldDecl& mutex_;
  TypeRules& types_;
  LockRegion& result_;
  UserCodeScan lockedCode_{method_.getASTContext().getSourceManager(), UserCodeScan::Lambdas::ReportCalls};
  UserCodeScan unlockedCode_{method_.getASTContext().getSourceManager(), UserCodeScan::Lambdas::ReportCalls};
  std::set<const CXXMethodDecl*> activeLambdas_;
  const CompoundStmt* scope_ = nullptr;
  std::map<const Stmt*, std::pair<const VarDecl*, const CompoundStmt*>> guards_;
  std::set<const CXXThisExpr*> receivers_;
  std::map<const VarDecl*, const Stmt*> locks_;
  std::set<const VarDecl*> locals_;
};
}  // namespace

void inspectLocks(const FunctionDecl& fd, const TrustList& trust, const LoanOptions& options, LockRegions& regions) {
  const auto* m = dyn_cast<CXXMethodDecl>(&fd);
  if (!fd.hasBody()) return;
  const auto* mutex = m ? selfLockingMutexOf(*m->getParent()) : nullptr;
  if (!mutex || isa<CXXConstructorDecl, CXXDestructorDecl>(m)) {
    IndirectCalls calls(fd.getASTContext().getSourceManager());
    if (!calls.TraverseStmt(fd.getBody()))
      regions[usrOf(fd)].failureWhenHeld = "indirect call under lock";
    return;
  }
  auto& r = regions[usrOf(fd)];
  r.name = m->getQualifiedNameAsString();
  r.requiresLock = !m->isStatic() && m->getAccess() == AS_private;
  std::set<std::string> assumptions;
  TypeRules types(fd.getASTContext(), trust, assumptions);
  RegionWalk walk(*m, *mutex, types, r);
  const auto t = m->getReturnType();
  if (!t->isVoidType() && (walk.borrowed(t) || !types.isValueType(t)))
    r.failure = "borrowed result";
  else if (walk.TraverseStmt(m->getBody()) && r.failure.empty()) {
    if (auto why = walk.checkLoans(options)) r.failure = "loans: " + *why;
  }
}

void reportLocks(const LockRegions& regions, const FactsMap& facts) {
  for (const auto& [id, r] : regions) {
    if (r.name.empty()) continue;  // auxiliary summary for an ordinary function
    std::string failure = r.failure;
    std::set<std::pair<std::string, bool>> seen;
    auto visit = [&](auto&& recurse, const std::string& key, bool held) -> void {
      if (!failure.empty() || !seen.emplace(key, held).second) return;
      const auto region = regions.find(key);
      if (held && region != regions.end() && !region->second.failureWhenHeld.empty()) {
        failure = region->second.failureWhenHeld;
        return;
      }
      if (region != regions.end() && !region->second.name.empty()) {
        const auto& target = region->second;
        if (held && target.acquires) failure = "nested acquisition";
        else if (!held && target.requiresLock) failure = "missing caller lock";
        else if (!target.failure.empty()) failure = "unproved method " + target.name;
        for (const auto& call : target.heldCalls) recurse(recurse, call, true);
        for (const auto& call : target.otherCalls) recurse(recurse, call, held);
        return;
      }
      const auto it = facts.find(key);
      if (it == facts.end()) {
        if (held) failure = "unknown locked call";
        return;
      }
      // A rejected body can have an incomplete ordinary call graph.
      if (held && it->second.local) failure = "unproved locked call " + it->second.name;
      if (held && !it->second.locks.empty()) failure = "nested acquisition";
      for (const auto& [call, info] : it->second.callees) {
        if (held && call.starts_with(kDispatchPrefix)) failure = "indirect call under lock";
        if (held && (call.starts_with(kAsyncPrefix) || call.starts_with(kParallelPrefix)))
          failure = "thread operation under lock";
        if (info.inProject || facts.contains(call)) recurse(recurse, call, held);
      }
    };
    visit(visit, id, r.requiresLock);
    // With no manual release, both exits restore exactly the entry state.
    const std::string exit = !failure.empty() ? "unknown" : r.requiresLock ? "held" : "free";
    llvm::errs() << "lock-flow " << r.name << " proof=" << (failure.empty() ? "yes" : "no")
                 << " entry=" << (r.requiresLock ? "held" : "free")
                 << " normal=" << exit << " exceptional=" << exit
                 << (failure.empty() ? "" : " reason=" + failure) << "\n";
  }
}
}  // namespace pork
