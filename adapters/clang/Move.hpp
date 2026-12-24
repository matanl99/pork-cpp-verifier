#pragma once

// std::move(x): ett lån av x som förbrukas. Delas av LocalCheck (Stone: x
// ska vara en lokal variabel eller värdeparameter som inte används efteråt,
// STN-57) och CTranslate (Silver: en kopia av x; x används aldrig igen).

#include "LibraryOrigin.hpp"
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>

namespace pork {

// Argumentet om `e` är ett anrop av std::move med ett argument, annars nullptr.
inline const clang::Expr* moveArg(const clang::Expr* e) {
  using namespace clang;
  if (e == nullptr) return nullptr;
  e = e->IgnoreParenImpCasts();
  if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr()->IgnoreParenImpCasts();
  const auto* c = dyn_cast<CallExpr>(e);
  if (c == nullptr || c->getNumArgs() != 1 || isa<CXXMemberCallExpr, CXXOperatorCallExpr>(c)) return nullptr;
  const FunctionDecl* fd = c->getDirectCallee();
  if (fd == nullptr || !library::inStdNamespace(*fd) || fd->getIdentifier() == nullptr) return nullptr;
  if (fd->getName() == "move") return c->getArg(0);
  // [forward]: std::forward<T>(x) with T not a reference is
  // static_cast<T&&>(x), a move as std::move(x) is (STN-72).
  if (fd->getName() == "forward") {
    const TemplateArgumentList* args = fd->getTemplateSpecializationArgs();
    if (args != nullptr && args->size() == 1 && args->get(0).getKind() == TemplateArgument::Type &&
        !args->get(0).getAsType()->isReferenceType())
      return c->getArg(0);
  }
  return nullptr;
}

}  // namespace pork
