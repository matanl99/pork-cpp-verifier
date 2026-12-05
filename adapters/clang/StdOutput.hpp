#pragma once

// STN-170: utskrift till standardströmmarna. Delas av LocalCheck (Stone) och
// LoanCheck (lånemodellen).

#include <clang/AST/Decl.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/Basic/SourceManager.h>

#include <string>

namespace pork {

// std::cout, std::cerr eller std::clog (namnet ur systemheadern), annars tomt.
inline std::string standardStream(const clang::Expr* e) {
  using namespace clang;
  const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (vd == nullptr || !vd->getASTContext().getSourceManager().isInSystemHeader(vd->getLocation())) return {};
  std::string name = vd->getQualifiedNameAsString();
  return name == "std::cout" || name == "std::cerr" || name == "std::clog" ? name : std::string();
}

// Strömmen längst till vänster i `std::cout << a << b`: e är std::cout själv
// eller ett `<<` ur en systemheader vars vänstra led är det, annars tomt.
inline std::string insertionStream(const clang::Expr* e) {
  using namespace clang;
  for (;;) {
    e = e->IgnoreParenImpCasts();
    const auto* oc = dyn_cast<CXXOperatorCallExpr>(e);
    if (oc == nullptr) return standardStream(e);
    const FunctionDecl* fd = oc->getDirectCallee();
    if (oc->getOperator() != OO_LessLess || oc->getNumArgs() != 2 || fd == nullptr ||
        !fd->getASTContext().getSourceManager().isInSystemHeader(fd->getLocation()))
      return {};
    e = oc->getArg(0);
  }
}

}  // namespace pork
