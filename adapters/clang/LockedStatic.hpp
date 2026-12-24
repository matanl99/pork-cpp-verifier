#pragma once

// STN-238 (experiment): an object of a self-locking class with static
// storage, and a function that only hands out a reference to one
// (`static T& instance() { static T t; return t; }`).

#include <clang/AST/Decl.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/Stmt.h>
#include <clang/Basic/SourceManager.h>

namespace pork {
namespace localcheck {
const clang::FieldDecl* selfLockingMutexOf(const clang::CXXRecordDecl& decl);  // LocalCheck.cpp
}

// An expression that runs none of the program's code: literals, constants
// and the library's constructors and functions.
inline bool libraryOnlyInit(const clang::Stmt* s) {
  using namespace clang;
  if (s == nullptr) return true;
  if (isa<LambdaExpr, CXXNewExpr, CXXThrowExpr, StmtExpr, CXXThisExpr>(s)) return false;
  const FunctionDecl* fd = nullptr;
  if (const auto* c = dyn_cast<CallExpr>(s)) fd = c->getDirectCallee();
  if (const auto* c = dyn_cast<CXXConstructExpr>(s)) fd = c->getConstructor();
  if ((isa<CallExpr>(s) || isa<CXXConstructExpr>(s)) &&
      (fd == nullptr || !fd->getASTContext().getSourceManager().isInSystemHeader(fd->getLocation())))
    return false;
  if (const auto* dr = dyn_cast<DeclRefExpr>(s)) {
    if (const auto* v = dyn_cast<VarDecl>(dr->getDecl()); v != nullptr && !v->isConstexpr()) return false;
    // A function of the program handed to the library, which may call it
    // (`std::invoke(make)`).
    if (const auto* f = dyn_cast<FunctionDecl>(dr->getDecl());
        f != nullptr && !f->getASTContext().getSourceManager().isInSystemHeader(f->getLocation()))
      return false;
  }
  for (const Stmt* k : s->children())
    if (!libraryOnlyInit(k)) return false;
  return true;
}

// `static T t;` whose construction runs none of the program's code: T's
// default constructor is not written by the program, and every field is
// built by the library or by a default member initializer that calls
// nothing of the program's. The first call then initializes t without
// coming back to the function it is in ([stmt.dcl]/3: that is undefined).
inline bool libraryOnlyDefaultConstruction(const clang::VarDecl& def, const clang::CXXRecordDecl& rd) {
  using namespace clang;
  const Expr* init = def.getInit();
  if (const auto* w = dyn_cast_or_null<ExprWithCleanups>(init)) init = w->getSubExpr();
  const auto* ce = dyn_cast_or_null<CXXConstructExpr>(init);
  if (ce == nullptr || ce->getNumArgs() != 0) return false;
  const CXXConstructorDecl* ctor = ce->getConstructor();
  if (ctor == nullptr || ctor->isUserProvided() || ctor->getParent()->getCanonicalDecl() != rd.getCanonicalDecl())
    return false;
  const SourceManager& sm = rd.getASTContext().getSourceManager();
  for (const FieldDecl* f : rd.fields()) {
    if (f->hasInClassInitializer()) {
      if (!libraryOnlyInit(f->getInClassInitializer())) return false;
      continue;
    }
    QualType ft = f->getType();
    if (const auto* at = rd.getASTContext().getAsArrayType(ft)) ft = rd.getASTContext().getBaseElementType(at);
    const CXXRecordDecl* fr = ft->getAsCXXRecordDecl();
    if (fr == nullptr) return false;  // a scalar without initializer: no value
    if (!sm.isInSystemHeader(fr->getLocation())) return false;
  }
  return true;
}

// Every access to the state of such an object goes through a member
// function that locks, and no loan into the state leaves the lock, so two
// functions that reach it are as two threads that share it.
// Initialization: constant (no code runs at start or at the first call: no
// order between translation units, no initialization that reaches itself),
// or, for a static local, a default construction that runs only the
// library's code at the first call (thread-safe, [stmt.dcl]/3).
// Destruction: at program exit, by the class's implicit destructor. A use
// after that (from the destructor of another object with static storage,
// from an exit handler) is outside what the verdict covers, as the
// assumption says.
inline bool lockedStaticObject(const clang::VarDecl& vd) {
  using namespace clang;
  if (vd.hasLocalStorage() || vd.getTLSKind() != VarDecl::TLS_None) return false;
  QualType t = vd.getType();
  if (t->isReferenceType() || t.isConstQualified() || t.isVolatileQualified()) return false;
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || localcheck::selfLockingMutexOf(*rd) == nullptr) return false;
  rd = rd->getDefinition();
  const VarDecl* def = vd.getDefinition();
  if (def == nullptr || def->isInvalidDecl() || def->getType()->isDependentType()) return false;
  if (def->getInit() == nullptr || def->getInit()->isValueDependent()) return false;
  if (const CXXDestructorDecl* d = rd->getDestructor(); d != nullptr && d->isUserProvided()) return false;
  if (def->hasConstantInitialization()) return true;
  return def->isStaticLocal() && libraryOnlyDefaultConstruction(*def, *rd);
}

// `e` names such an object: the variable itself, or a static data member.
inline const clang::VarDecl* lockedStaticRef(const clang::Expr* e) {
  using namespace clang;
  if (e == nullptr) return nullptr;
  e = e->IgnoreParenImpCasts();
  const VarDecl* vd = nullptr;
  if (const auto* dr = dyn_cast<DeclRefExpr>(e)) vd = dyn_cast<VarDecl>(dr->getDecl());
  else if (const auto* m = dyn_cast<MemberExpr>(e)) vd = dyn_cast<VarDecl>(m->getMemberDecl());
  return vd != nullptr && lockedStaticObject(*vd) ? vd : nullptr;
}

// A function with a visible body, not a member function of an object, that
// returns `T&` for a self-locking T and whose every return names one
// object of that kind. The variable, or null.
inline const clang::VarDecl* lockedAccessor(const clang::FunctionDecl& fd) {
  using namespace clang;
  const FunctionDecl* def = nullptr;
  if (!fd.hasBody(def) || def == nullptr) return nullptr;
  if (const auto* md = dyn_cast<CXXMethodDecl>(def); md != nullptr && !md->isStatic()) return nullptr;
  QualType ret = def->getReturnType();
  if (!ret->isLValueReferenceType() || ret->getPointeeType().isConstQualified() ||
      ret->getPointeeType().isVolatileQualified())
    return nullptr;
  struct Returns : RecursiveASTVisitor<Returns> {
    const VarDecl* one = nullptr;
    bool ok = true, any = false;
    bool TraverseLambdaExpr(LambdaExpr*) { return true; }
    bool VisitReturnStmt(ReturnStmt* r) {
      const VarDecl* vd = lockedStaticRef(r->getRetValue());
      if (vd == nullptr || (one != nullptr && one->getCanonicalDecl() != vd->getCanonicalDecl())) ok = false;
      one = vd;
      any = true;
      return true;
    }
  } v;
  v.TraverseStmt(def->getBody());
  return v.ok && v.any ? v.one : nullptr;
}

// A call of such a function.
inline const clang::VarDecl* lockedAccessorCall(const clang::Expr* e) {
  using namespace clang;
  if (e == nullptr) return nullptr;
  const auto* call = dyn_cast<CallExpr>(e->IgnoreParenImpCasts());
  if (call == nullptr || isa<CXXMemberCallExpr>(call) || isa<CXXOperatorCallExpr>(call)) return nullptr;
  const FunctionDecl* fd = call->getDirectCallee();
  return fd != nullptr ? lockedAccessor(*fd) : nullptr;
}

}  // namespace pork
