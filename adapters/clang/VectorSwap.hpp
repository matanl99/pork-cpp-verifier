#pragma once

#include "LibraryOrigin.hpp"

namespace pork::library {

// The origin of the saved positions that Stone can transfer across a
// vector swap. Share this test with the two value models. Neither of
// them can yet rebind a saved address when the two values trade places.
inline const clang::CXXMemberCallExpr* savedElement(const clang::VarDecl& v) {
  using namespace clang;
  if (!v.hasInit()) return nullptr;
  const Expr* e = v.getInit()->IgnoreParenImpCasts();
  if (!v.getType()->isReferenceType()) {
    if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr()->IgnoreParenImpCasts();
    if (auto step = iteratorStep(e)) e = step->base->IgnoreParenImpCasts();
  }
  const auto* mc = dyn_cast<CXXMemberCallExpr>(e);
  if (!mc || mc->getNumArgs()) return nullptr;
  const auto* method = mc->getMethodDecl();
  if (!method || !method->getIdentifier() || !systemDeclaration(*method)) return nullptr;
  auto name = method->getName();
  if (v.getType()->isReferenceType() ? (name == "front" || name == "back") : (name == "begin" || name == "cbegin"))
    return mc;
  return nullptr;
}

inline bool vectorSwapWithLoan(const clang::CallExpr& call) {
  using namespace clang;
  const auto* mc = dyn_cast<CXXMemberCallExpr>(&call);
  if (!mc || mc->getNumArgs() != 1) return false;
  const auto* md = mc->getMethodDecl();
  if (!md || !md->getIdentifier() || md->getName() != "swap" || !md->getParent()->getIdentifier() ||
      md->getParent()->getName() != "vector" || !systemDeclaration(*md)) return false;
  auto variable = [](const Expr* e) -> const VarDecl* {
    const auto* d = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
    return d ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
  };
  const auto* a = variable(mc->getImplicitObjectArgument());
  const auto* b = variable(mc->getArg(0));
  if (!a || !b) return false;
  const auto* f = dyn_cast_or_null<FunctionDecl>(a->getParentFunctionOrMethod());
  if (!f || !f->hasBody()) return false;
  auto scan = [&](auto& visit, const Stmt* st) -> bool {
    if (!st) return false;
    if (const auto* ds = dyn_cast<DeclStmt>(st))
      for (const Decl* d : ds->decls())
        if (const auto* v = dyn_cast<VarDecl>(d))
          if (const auto* init = savedElement(*v)) {
            const auto* source = variable(init->getImplicitObjectArgument());
            if (source == a || source == b) return true;
          }
    for (const Stmt* child : st->children())
      if (visit(visit, child)) return true;
    return false;
  };
  return scan(scan, f->getBody());
}

}  // namespace pork::library
