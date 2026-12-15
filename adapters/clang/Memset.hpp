#pragma once

#include <clang/AST/Decl.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/Basic/SourceManager.h>

#include <optional>
#include <utility>

#include "Lookup.hpp"

namespace pork {

using namespace clang;

// STN-17 (memset över hela objektet): `memset(&x, c, sizeof x)` (std:: eller
// inte), `memset(a, c, sizeof a)` för en array a, eller `sizeof(T)` med T x:s
// typ. x är en lokal eller en referensparameter. Ger x och namnet på x i d.
// Bara formen; typen och bytevärdet granskar Checker::memsetStmt.
inline const clang::FunctionDecl* memsetFunction(const CallExpr& c) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || isa<CXXMethodDecl>(fd) || fd->getNumParams() != 3 || c.getNumArgs() != 3 ||
      !hasName(fd, "memset") || !fd->getASTContext().getSourceManager().isInSystemHeader(fd->getLocation()))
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


// Målet `&x` (eller x för en array) i ett bytesanrop: x och namnet på x, när
// x är en lokal (inte en referens) eller en T&-parameter.
inline std::optional<std::pair<const clang::VarDecl*, const clang::DeclRefExpr*>> byteObject(const Expr* e,
                                                                                            bool param) {
  const Expr* d = e->IgnoreParenImpCasts();
  bool address = false;
  if (const auto* u = dyn_cast<UnaryOperator>(d); u != nullptr && u->getOpcode() == UO_AddrOf) {
    d = u->getSubExpr()->IgnoreParens();
    address = true;
  }
  const auto* dr = dyn_cast<DeclRefExpr>(d);
  const auto* x = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (x == nullptr) return std::nullopt;
  if (!address && !x->getType().getNonReferenceType()->isConstantArrayType()) return std::nullopt;
  bool local = x->hasLocalStorage() && !isa<ParmVarDecl>(x) && !x->getType()->isReferenceType();
  bool refParam = isa<ParmVarDecl>(x) && (x->getType()->isLValueReferenceType() || (param && !x->getType()->isReferenceType() &&
                                                                                     !x->getType()->isPointerType()));
  if (!local && !refParam) return std::nullopt;
  return std::pair{x, dr};
}

// STN-17, STN-39 (memcpy och memmove över hela objekt): `memcpy(&x, &y, n)`
// (std:: eller inte, också memmove) där x är som i memset, y en lokal, en
// parameter eller (för en char-array x) en strängliteral, och n är `sizeof`
// av x, y eller deras typer. Bara formen; typerna och storleken granskar
// Checker::memcpyStmt.
struct ByteCopy {
  const clang::VarDecl* x = nullptr;
  const clang::DeclRefExpr* xRef = nullptr;
  const clang::VarDecl* y = nullptr;  // nullptr: källan är en strängliteral
  const clang::DeclRefExpr* yRef = nullptr;
  const clang::StringLiteral* literal = nullptr;
  bool move = false;  // memmove: x och y får överlappa
};
inline const clang::FunctionDecl* memcpyFunction(const CallExpr& c) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || isa<CXXMethodDecl>(fd) || fd->getNumParams() != 3 || c.getNumArgs() != 3 ||
      (!hasName(fd, "memcpy") && !hasName(fd, "memmove")) ||
      !fd->getASTContext().getSourceManager().isInSystemHeader(fd->getLocation()))
    return nullptr;
  return fd;
}
inline std::optional<ByteCopy> memcpyWhole(const CallExpr& c) {
  const FunctionDecl* fd = memcpyFunction(c);
  if (fd == nullptr) return std::nullopt;
  auto dst = byteObject(c.getArg(0), false);
  if (!dst) return std::nullopt;
  ByteCopy b{dst->first, dst->second, nullptr, nullptr, nullptr, hasName(fd, "memmove")};
  if (const auto* lit = dyn_cast<StringLiteral>(c.getArg(1)->IgnoreParenImpCasts())) {
    b.literal = lit;
  } else {
    auto src = byteObject(c.getArg(1), true);
    if (!src) return std::nullopt;
    b.y = src->first;
    b.yRef = src->second;
  }
  const auto* n = dyn_cast<UnaryExprOrTypeTraitExpr>(c.getArg(2)->IgnoreParenImpCasts());
  if (n == nullptr || n->getKind() != UETT_SizeOf) return std::nullopt;
  ASTContext& ctx = b.x->getASTContext();
  QualType tx = b.x->getType().getNonReferenceType();
  QualType ty = b.y != nullptr ? b.y->getType().getNonReferenceType() : b.literal->getType();
  if (n->isArgumentType()) {
    if (!ctx.hasSameUnqualifiedType(n->getArgumentType(), tx) && !ctx.hasSameUnqualifiedType(n->getArgumentType(), ty))
      return std::nullopt;
  } else {
    const auto* nr = dyn_cast<DeclRefExpr>(n->getArgumentExpr()->IgnoreParens());
    if (nr == nullptr || (nr->getDecl() != b.x && (b.y == nullptr || nr->getDecl() != b.y))) return std::nullopt;
  }
  return b;
}

// Målet för memset eller memcpy/memmove över hela x (STN-17): x skrivs helt.
inline std::optional<std::pair<const clang::VarDecl*, const clang::DeclRefExpr*>> wholeWrite(const CallExpr& c) {
  if (auto m = memsetWhole(c)) return m;
  if (auto m = memcpyWhole(c)) return std::pair{m->x, m->xRef};
  return std::nullopt;
}
inline bool byteFunction(const CallExpr& c) { return memsetFunction(c) != nullptr || memcpyFunction(c) != nullptr; }

}  // namespace pork
