#pragma once

#include <clang/AST/Decl.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/Basic/SourceManager.h>

#include <optional>
#include <utility>

namespace pork {

using namespace clang;

// STN-17 (memset över hela objektet): `memset(&x, c, sizeof x)` (std:: eller
// inte), `memset(a, c, sizeof a)` för en array a, eller `sizeof(T)` med T x:s
// typ. x är en lokal eller en referensparameter. Ger x och namnet på x i d.
// Bara formen; typen och bytevärdet granskar Checker::memsetStmt.
inline const clang::FunctionDecl* memsetFunction(const CallExpr& c) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || isa<CXXMethodDecl>(fd) || fd->getNumParams() != 3 || c.getNumArgs() != 3 ||
      fd->getName() != "memset" || !fd->getASTContext().getSourceManager().isInSystemHeader(fd->getLocation()))
    return nullptr;
  return fd;
}
inline std::optional<std::pair<const clang::VarDecl*, const clang::DeclRefExpr*>> memsetWhole(const CallExpr& c) {
  if (memsetFunction(c) == nullptr) return std::nullopt;
  const Expr* d = c.getArg(0)->IgnoreParenImpCasts();
  bool address = false;
  if (const auto* u = dyn_cast<UnaryOperator>(d); u != nullptr && u->getOpcode() == UO_AddrOf) {
    d = u->getSubExpr()->IgnoreParens();
    address = true;
  }
  const auto* dr = dyn_cast<DeclRefExpr>(d);
  const auto* x = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (x == nullptr) return std::nullopt;
  QualType t = x->getType().getNonReferenceType();
  if (!address && !t->isConstantArrayType()) return std::nullopt;  // en array ger sin pekare själv
  bool local = x->hasLocalStorage() && !isa<ParmVarDecl>(x) && !x->getType()->isReferenceType();
  bool refParam = isa<ParmVarDecl>(x) && x->getType()->isLValueReferenceType();
  if (!local && !refParam) return std::nullopt;
  const auto* n = dyn_cast<UnaryExprOrTypeTraitExpr>(c.getArg(2)->IgnoreParenImpCasts());
  if (n == nullptr || n->getKind() != UETT_SizeOf) return std::nullopt;
  ASTContext& ctx = x->getASTContext();
  if (n->isArgumentType()) {
    if (!ctx.hasSameUnqualifiedType(n->getArgumentType(), t)) return std::nullopt;
  } else {
    const auto* nr = dyn_cast<DeclRefExpr>(n->getArgumentExpr()->IgnoreParens());
    if (nr == nullptr || nr->getDecl() != x) return std::nullopt;
  }
  return std::pair{x, dr};
}

}  // namespace pork
