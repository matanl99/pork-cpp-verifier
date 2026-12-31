#pragma once

// STN-266: a std::condition_variable field of a self-locking class
// (STN-238), notify_one and notify_all, and the one form of wait:
// `cv.wait(lock, [this] { return expr; });` with a local std::unique_lock
// of the class's own mutex.

#include "LibraryOrigin.hpp"

#include <clang/AST/DeclCXX.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/ParentMapContext.h>
#include <clang/AST/StmtCXX.h>

#include <optional>
#include <string>

namespace pork::conditions {

// std::condition_variable (not std::condition_variable_any), as the library
// declares it.
inline bool conditionVariableRecord(const clang::CXXRecordDecl* rd) {
  return rd != nullptr && library::systemDeclaration(*rd) && rd->getQualifiedNameAsString() == "std::condition_variable";
}

inline bool conditionVariableType(clang::QualType t) {
  if (t.isNull() || t->isReferenceType()) return false;
  return conditionVariableRecord(t.getCanonicalType()->getAsCXXRecordDecl());
}

// A condition variable field of a class: not a reference, not mutable.
inline bool conditionField(const clang::FieldDecl& f) {
  return !f.isMutable() && conditionVariableType(f.getType());
}

// The member of std::condition_variable that c calls, or null.
inline const clang::CXXMethodDecl* conditionMember(const clang::CallExpr& c) {
  const auto* m = llvm::dyn_cast_or_null<clang::CXXMethodDecl>(c.getDirectCallee());
  return m != nullptr && conditionVariableRecord(m->getParent()) ? m : nullptr;
}

// The field of *this that c is called on (`ready_.notify_one()`), or null.
inline const clang::FieldDecl* receiverField(const clang::CXXMemberCallExpr& c) {
  const auto* me = llvm::dyn_cast_or_null<clang::MemberExpr>(c.getImplicitObjectArgument()->IgnoreParenImpCasts());
  if (me == nullptr || !llvm::isa<clang::CXXThisExpr>(me->getBase()->IgnoreParenImpCasts())) return nullptr;
  const auto* f = llvm::dyn_cast<clang::FieldDecl>(me->getMemberDecl());
  return f != nullptr && conditionField(*f) ? f : nullptr;
}

// The lambda written in place as an argument (through clang's copy of the
// closure).
inline const clang::LambdaExpr* lambdaArgument(const clang::Expr* a) {
  for (;;) {
    a = a->IgnoreImplicit();
    if (const auto* l = llvm::dyn_cast<clang::LambdaExpr>(a)) return l;
    const auto* ce = llvm::dyn_cast<clang::CXXConstructExpr>(a);
    if (ce == nullptr || ce->getNumArgs() != 1) return nullptr;
    a = ce->getArg(0);
  }
}

// The guard of a wait: the variable its first argument names.
inline const clang::VarDecl* waitGuard(const clang::CXXMemberCallExpr& c) {
  if (c.getNumArgs() < 1) return nullptr;
  const auto* d = llvm::dyn_cast<clang::DeclRefExpr>(c.getArg(0)->IgnoreParenImpCasts());
  return d != nullptr ? llvm::dyn_cast<clang::VarDecl>(d->getDecl()) : nullptr;
}

// What is wrong with a call of a std::condition_variable member on a field
// of *this, apart from the lock and the predicate's body (LockRegions):
// nullopt for notify_one, notify_all and wait(lock, lambda).
inline std::optional<std::string> memberReason(const clang::CXXMemberCallExpr& c, const clang::CXXMethodDecl& m,
                                               const std::string& field) {
  const std::string n = m.getNameAsString();
  if (n == "notify_one" || n == "notify_all") return std::nullopt;
  if (n == "wait" && c.getNumArgs() == 1) return "waits on '" + field + "' without a predicate (STN-266)";
  if (n == "wait" && c.getNumArgs() == 2) {
    if (lambdaArgument(c.getArg(1)) == nullptr)
      return "waits on '" + field + "' with a predicate that is not a lambda written in place (STN-266)";
    return std::nullopt;
  }
  return "calls std::condition_variable::" + n + " on '" + field +
         "': only notify_one, notify_all and wait with a predicate (STN-266)";
}

// The wait on a condition variable field of *this that le is the predicate
// of (`ready_.wait(lock, [this] { ... })`), or null.
inline const clang::CXXMemberCallExpr* waitOf(const clang::LambdaExpr& le, clang::ASTContext& ctx) {
  const clang::Stmt* cur = &le;
  for (int i = 0; i < 6; ++i) {
    auto parents = ctx.getParents(*cur);
    if (parents.size() != 1) return nullptr;
    const auto* up = parents[0].get<clang::Expr>();
    if (up == nullptr) return nullptr;
    if (const auto* mc = llvm::dyn_cast<clang::CXXMemberCallExpr>(up)) {
      const clang::CXXMethodDecl* m = conditionMember(*mc);
      return m != nullptr && m->getNameAsString() == "wait" && mc->getNumArgs() == 2 &&
                     receiverField(*mc) != nullptr && lambdaArgument(mc->getArg(1)) == &le
                 ? mc
                 : nullptr;
    }
    if (!llvm::isa<clang::ImplicitCastExpr, clang::MaterializeTemporaryExpr, clang::CXXBindTemporaryExpr,
                   clang::CXXConstructExpr, clang::ParenExpr>(up))
      return nullptr;
    cur = up;
  }
  return nullptr;
}

// An operand of a call of std::condition_variable on a field of *this: the
// field itself (`ready_` in `ready_.notify_one()`) or the guard passed to a
// wait (`lock` in `ready_.wait(lock, pred)`). Their types are not value
// types; the call's form is checked by LockRegions (STN-266).
inline bool conditionOperand(const clang::Expr& e, clang::ASTContext& ctx) {
  const clang::Expr* cur = &e;
  for (int i = 0; i < 4; ++i) {
    auto parents = ctx.getParents(*cur);
    if (parents.size() != 1) return false;
    const auto* up = parents[0].get<clang::Expr>();
    if (up == nullptr) return false;
    if (const auto* mc = llvm::dyn_cast<clang::CXXMemberCallExpr>(up)) {
      if (conditionMember(*mc) == nullptr || receiverField(*mc) == nullptr) return false;
      if (mc->getImplicitObjectArgument() != nullptr &&
          mc->getImplicitObjectArgument()->IgnoreParenImpCasts() == e.IgnoreParenImpCasts())
        return true;
      return mc->getNumArgs() == 2 && mc->getArg(0)->IgnoreParenImpCasts() == e.IgnoreParenImpCasts() &&
             llvm::isa<clang::DeclRefExpr>(e.IgnoreParenImpCasts());
    }
    if (!llvm::isa<clang::ImplicitCastExpr, clang::ParenExpr, clang::MemberExpr>(up)) return false;
    cur = up;
  }
  return false;
}

}  // namespace pork::conditions
