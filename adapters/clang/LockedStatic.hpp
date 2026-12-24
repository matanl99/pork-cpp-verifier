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

namespace pork {
namespace localcheck {
const clang::FieldDecl* selfLockingMutexOf(const clang::CXXRecordDecl& decl);  // LocalCheck.cpp
}

// Every access to the state of such an object goes through a member
// function that locks, and no loan into the state leaves the lock, so two
// functions that reach it are as two threads that share it. Only with
// constant initialization (no code runs at start or at the first call: no
// order between translation units, no initialization that reaches itself)
// and a trivial destructor (nothing ends at program exit: no use after it).
inline bool lockedStaticObject(const clang::VarDecl& vd) {
  using namespace clang;
  if (vd.hasLocalStorage() || vd.getTLSKind() != VarDecl::TLS_None) return false;
  QualType t = vd.getType();
  if (t->isReferenceType() || t.isConstQualified() || t.isVolatileQualified()) return false;
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || localcheck::selfLockingMutexOf(*rd) == nullptr) return false;
  const VarDecl* def = vd.getDefinition();
  if (def == nullptr || def->isInvalidDecl() || def->getType()->isDependentType()) return false;
  if (def->getInit() == nullptr || def->getInit()->isValueDependent()) return false;
  return def->hasConstantInitialization() && t.isDestructedType() == QualType::DK_none;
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
