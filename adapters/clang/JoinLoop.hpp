// STN-210: `for (std::jthread& t : v) t.join();` over a local
// std::vector<std::jthread>, with nothing else in the body.
#pragma once
#include "ThreadFlow.hpp"

#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/StmtCXX.h>

namespace pork {

// A local std::vector<std::jthread> (std's own), not a reference.
inline bool localThreadVector(const clang::VarDecl* vd) {
  if (vd == nullptr || !vd->hasLocalStorage() || vd->getType()->isReferenceType()) return false;
  const auto* spec = llvm::dyn_cast_or_null<clang::ClassTemplateSpecializationDecl>(vd->getType()->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getQualifiedNameAsString() != "std::vector" || spec->getTemplateArgs().size() < 1 ||
      spec->getTemplateArgs()[0].getKind() != clang::TemplateArgument::Type)
    return false;
  const clang::CXXRecordDecl* e = spec->getTemplateArgs()[0].getAsType()->getAsCXXRecordDecl();
  return e != nullptr && e->getQualifiedNameAsString() == "std::jthread" &&
         e->getASTContext().getSourceManager().isInSystemHeader(e->getLocation());
}

inline bool joinsLoopElement(const clang::Stmt* body, const clang::VarDecl* t) {
  const auto* e = llvm::dyn_cast<clang::Expr>(body);
  if (const auto* w = e != nullptr ? llvm::dyn_cast<clang::ExprWithCleanups>(e) : nullptr) e = w->getSubExpr();
  const auto* mc = e != nullptr ? llvm::dyn_cast<clang::CXXMemberCallExpr>(e->IgnoreParens()) : nullptr;
  if (mc == nullptr || mc->getMethodDecl() == nullptr || mc->getMethodDecl()->getNameAsString() != "join" ||
      mc->getNumArgs() != 0)
    return false;
  const auto* o = llvm::dyn_cast<clang::DeclRefExpr>(mc->getImplicitObjectArgument()->IgnoreParenImpCasts());
  return o != nullptr && o->getDecl() == t;
}

// The vector a join loop runs over, else nullptr. Leaving the loop the
// normal way (no break: the body has nothing else) has joined every thread.
inline const clang::VarDecl* joinLoopVector(const clang::CXXForRangeStmt& rf, bool threadFlow) {
  const auto* d = llvm::dyn_cast<clang::DeclRefExpr>(rf.getRangeInit()->IgnoreParenImpCasts());
  const auto* v = d != nullptr ? llvm::dyn_cast<clang::VarDecl>(d->getDecl()) : nullptr;
  if (!localThreadVector(v)) return nullptr;
  const clang::VarDecl* t = rf.getLoopVariable();
  if (t == nullptr || !t->getType()->isLValueReferenceType() || t->getType().getNonReferenceType().isConstQualified())
    return nullptr;
  const clang::Stmt* body = rf.getBody();
  if (const auto* cs = llvm::dyn_cast<clang::CompoundStmt>(body)) {
    if (cs->size() != 1) return threadFlow && extendedJoinLoop(rf) ? v : nullptr;
    body = cs->body_front();
  }
  return joinsLoopElement(body, t) ? v : nullptr;
}

}  // namespace pork
