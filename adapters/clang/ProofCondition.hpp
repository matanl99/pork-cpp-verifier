#pragma once

#include "CStdTypes.hpp"
#include "Span.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/Basic/SourceManager.h>

namespace pork::ctranslate {

// A modeled size read uses only the entry object. Reject arbitrary methods,
// indirect receivers and user specializations, even if spelled size().
inline bool proofSizeRead(const clang::CXXMemberCallExpr& call, const clang::SourceManager& sm, bool allowThis) {
  using namespace clang;
  const auto* method = call.getMethodDecl();
  if (!method || !method->getIdentifier() || method->getName() != "size" || !method->isConst() ||
      method->isVirtual() || call.getNumArgs() || !sm.isInSystemHeader(method->getLocation()))
    return false;
  if (const auto* body = method->getDefinition(); body && !sm.isInSystemHeader(body->getLocation()))
    return false;
  const Expr* object = call.getImplicitObjectArgument()->IgnoreParenImpCasts();
  QualType t = object->getType();
  if (t.isVolatileQualified() || t->getAsCXXRecordDecl() != method->getParent() ||
      !(sequenceSpec(t) || stdArraySpec(t) || silverSpanSpec(t) || viewSpec(t) || assocSpec(t)))
    return false;
  while (const auto* member = dyn_cast<MemberExpr>(object)) {
    if (!isa<FieldDecl>(member->getMemberDecl())) return false;
    // Only the implicit object may start a path with an arrow.
    if (member->isArrow()) return allowThis && isa<CXXThisExpr>(member->getBase()->IgnoreParenImpCasts());
    object = member->getBase()->IgnoreParenImpCasts();
  }
  const auto* ref = dyn_cast<DeclRefExpr>(object);
  return ref && isa<ParmVarDecl>(ref->getDecl());
}

inline bool validProofCondition(const clang::Expr* bound, const clang::ASTContext& ctx, bool allowThis = true) {
  using namespace clang;
  // A domain is evaluated on entry. Do not let a local, global or
  // callback supply a hidden input to the fallback proof.
  auto valid = [&](this auto&& self, const Stmt* s) -> bool {
    if (const auto* ref = dyn_cast<DeclRefExpr>(s))
      return isa<ParmVarDecl, EnumConstantDecl>(ref->getDecl());
    if (const auto* call = dyn_cast<CXXMemberCallExpr>(s)) return proofSizeRead(*call, ctx.getSourceManager(), allowThis);
    if (isa<CallExpr, LambdaExpr, StmtExpr, CXXThisExpr>(s)) return false;
    // Clang conservatively flags calls and the expressions enclosing
    // them. Only let ordinary arithmetic wrappers propagate a size read.
    if (const auto* e = dyn_cast<Expr>(s); e && e->HasSideEffects(ctx)) {
      if (const auto* b = dyn_cast<BinaryOperator>(e)) {
        if (b->isAssignmentOp()) return false;
      } else if (const auto* u = dyn_cast<UnaryOperator>(e)) {
        if (u->isIncrementDecrementOp()) return false;
      } else if (!isa<ParenExpr, CastExpr, ConditionalOperator>(e)) {
        return false;
      }
      if (e->HasSideEffects(ctx, false)) return false;
    }
    for (auto* sub : s->children())
      if (sub && !self(sub)) return false;
    return true;
  };
  return valid(bound);
}

}  // namespace pork::ctranslate
