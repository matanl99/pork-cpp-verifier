#pragma once

#include "OwningField.hpp"
#include <clang/AST/ParentMapContext.h>

namespace pork {
// An ownership result has one consumer. A named local is supported only
// when the next statement deletes it and there is no other use.
inline const clang::CXXDeleteExpr* ownerConsumer(const clang::Expr* call, clang::ASTContext& ctx) {
  using namespace clang;
  if (!call) return nullptr;
  auto scalar = [](const CXXDeleteExpr* d) {
    return d && !d->isArrayForm() && owning_detail::globalAllocation(d->getOperatorDelete()) ? d : nullptr;
  };
  auto parents = ctx.getParents(*call);
  if (parents.size() != 1) return nullptr;
  if (const auto* d = parents[0].get<CXXDeleteExpr>()) return scalar(d);
  const auto* local = parents[0].get<VarDecl>();
  if (!local || !local->hasLocalStorage() || local->getInit() != call ||
      !ctx.hasSameType(local->getType(), call->getType())) return nullptr;
  auto declarations = ctx.getParents(*local);
  if (declarations.size() != 1) return nullptr;
  const auto* decl = declarations[0].get<DeclStmt>();
  if (!decl || !decl->isSingleDecl()) return nullptr;
  auto blocks = ctx.getParents(*decl);
  if (blocks.size() != 1) return nullptr;
  const auto* block = blocks[0].get<CompoundStmt>();
  if (!block) return nullptr;
  auto it = std::find(block->body_begin(), block->body_end(), decl);
  if (it == block->body_end() || ++it == block->body_end()) return nullptr;
  const auto* d = scalar(dyn_cast<CXXDeleteExpr>(*it));
  if (!d) return nullptr;
  const auto* use = dyn_cast<DeclRefExpr>(d->getArgument()->IgnoreParenImpCasts());
  if (!use || use->getDecl() != local) return nullptr;
  auto mentions = [&](auto& visit, const Stmt* s) -> bool {
    if (!s) return false;
    if (const auto* r = dyn_cast<DeclRefExpr>(s); r && r->getDecl() == local) return true;
    for (const auto* child : s->children())
      if (visit(visit, child)) return true;
    return false;
  };
  while (++it != block->body_end())
    if (mentions(mentions, *it)) return nullptr;
  return d;
}

inline bool consumesOwner(const clang::CXXDeleteExpr& d, OwningFields& owners, clang::ASTContext& ctx) {
  using namespace clang;
  if (!testOwnerFlow()) return false;
  const Expr* e = d.getArgument()->IgnoreParenImpCasts();
  if (const auto* ref = dyn_cast<DeclRefExpr>(e)) {
    const auto* local = dyn_cast<VarDecl>(ref->getDecl());
    if (!local || !local->hasLocalStorage() || !local->getInit()) return false;
    e = local->getInit();
  }
  const auto* call = dyn_cast<CXXMemberCallExpr>(e);
  return call && owners.effect(call->getMethodDecl()) == OwnerEffect::release && ownerConsumer(call, ctx) == &d;
}
}  // namespace pork
