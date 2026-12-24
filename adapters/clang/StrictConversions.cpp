// STN-19: optional source-level checks, independent of Silver's range proofs.
#include "StrictConversions.hpp"
#include <clang/AST/ASTContext.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/ExprConcepts.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/Basic/SourceManager.h>

using namespace clang;

namespace pork {
namespace {
using Problem = std::optional<std::string>;

bool fitsType(ASTContext& ctx, QualType from, QualType to) {
  if (from->isPointerType() || from->isMemberPointerType()) return false;
  if (from->isBooleanType()) return true;
  if (to->isBooleanType()) return false;
  if (from->isRealFloatingType())
    return to->isRealFloatingType() && ctx.getFloatingTypeOrder(from, to) <= 0;
  bool signedFrom = from->isSignedIntegerOrEnumerationType();
  unsigned bits = ctx.getIntWidth(from) - unsigned(signedFrom);
  if (to->isRealFloatingType()) {
    const auto& sem = ctx.getFloatTypeSemantics(to);
    return bits <= llvm::APFloat::semanticsPrecision(sem) &&
           int(bits) <= llvm::APFloat::semanticsMaxExponent(sem);
  }
  bool signedTo = to->isSignedIntegerOrEnumerationType();
  return (!signedFrom || signedTo) && bits <= ctx.getIntWidth(to) - unsigned(signedTo);
}

bool fitsConstant(ASTContext& ctx, const Expr& e, QualType to) {
  APValue value;
  if (!e.isCXX11ConstantExpr(ctx, &value)) return false;
  if (to->isRealFloatingType()) {
    const auto& sem = ctx.getFloatTypeSemantics(to);
    if (value.isInt()) {
      auto f = llvm::APFloat::getZero(sem);
      return f.convertFromAPInt(value.getInt(), value.getInt().isSigned(), llvm::APFloat::rmNearestTiesToEven) ==
             llvm::APFloat::opOK;
    }
    if (!value.isFloat()) return false;
    bool loses = false;
    auto f = value.getFloat();
    return f.convert(sem, llvm::APFloat::rmNearestTiesToEven, &loses) == llvm::APFloat::opOK && !loses;
  }
  unsigned width = to->isBooleanType() ? 1 : ctx.getIntWidth(to);
  bool sign = to->isSignedIntegerOrEnumerationType();
  if (value.isInt()) {
    const auto& i = value.getInt();
    if (i.isNegative()) return sign && i.isSignedIntN(width);
    return i.getActiveBits() <= width - unsigned(sign);
  }
  if (!value.isFloat()) return false;
  llvm::APSInt result(width, !sign);
  bool exact = false;
  return value.getFloat().convertToInteger(result, llvm::APFloat::rmTowardZero, &exact) == llvm::APFloat::opOK && exact;
}

// The condition of an `if constexpr` comes wrapped in a ConstantExpr.
bool isCond(const Expr* cond, const Stmt* child) {
  if (cond == child) return true;
  const auto* c = dyn_cast_or_null<ConstantExpr>(cond);
  return c != nullptr && c->getSubExpr() == child;
}

bool condition(const Stmt* parent, const Stmt* child) {
  if (const auto* s = dyn_cast_or_null<IfStmt>(parent)) return isCond(s->getCond(), child);
  if (const auto* s = dyn_cast_or_null<WhileStmt>(parent)) return s->getCond() == child;
  if (const auto* s = dyn_cast_or_null<DoStmt>(parent)) return s->getCond() == child;
  if (const auto* s = dyn_cast_or_null<ForStmt>(parent)) return s->getCond() == child;
  if (const auto* s = dyn_cast_or_null<AbstractConditionalOperator>(parent)) return s->getCond() == child;
  if (const auto* s = dyn_cast_or_null<UnaryOperator>(parent)) return s->getOpcode() == UO_LNot;
  if (const auto* s = dyn_cast_or_null<BinaryOperator>(parent)) return s->isLogicalOp();
  return false;
}

struct Check {
  ASTContext& ctx;

  Problem conversion(const Expr& at, QualType from, QualType to, const Expr* value) {
    if (from->isDependentType() || to->isDependentType() ||
        !(to->isIntegerType() || to->isRealFloatingType()) ||
        !(from->isIntegerType() || from->isRealFloatingType() ||
          (to->isBooleanType() && (from->isPointerType() || from->isMemberPointerType()))))
      return {};
    if (fitsType(ctx, from, to) || (value && !value->isValueDependent() && fitsConstant(ctx, *value, to))) return {};
    auto line = ctx.getSourceManager().getExpansionLineNumber(at.getExprLoc());
    const auto& policy = ctx.getPrintingPolicy();
    return "implicit conversion from '" + from.getAsString(policy) + "' to '" + to.getAsString(policy) +
           "' may lose value at line " + std::to_string(line) + " (STN-19, --stone-strict)";
  }

  Problem visitCondition(const Expr* cond, const Stmt* parent) {
    if (const auto* c = dyn_cast_or_null<ConstantExpr>(cond)) cond = c->getSubExpr();
    return visit(cond, parent);
  }

  Problem visit(const Stmt* s, const Stmt* parent = nullptr) {
    if (!s || isa<UnaryExprOrTypeTraitExpr, CXXNoexceptExpr, RequiresExpr>(s)) return {};
    if (const auto* l = dyn_cast<LambdaExpr>(s)) {
      for (const Expr* init : l->capture_inits())
        if (auto r = visit(init)) return r;
      // Lambda bodies belong to the enclosing Stone verdict. Check
      // generic lambdas only with the types of their instantiations.
      if (const auto* t = l->getDependentCallOperator()) {
        for (const auto* spec : t->specializations())
          if (auto r = visit(spec->getBody())) return r;
        return {};
      }
      return visit(l->getBody());
    }
    if (const auto* i = dyn_cast<IfStmt>(s); i && i->isConstexpr()) {
      if (auto kept = i->getNondiscardedCase(ctx)) {
        if (auto r = visit(i->getInit())) return r;
        if (auto r = visit(i->getConditionVariableDeclStmt())) return r;
        // The condition chooses the branch: a conversion in it that loses
        // a value chooses another one (`-1 < 3u`). Only its own conversion
        // to bool is a condition's.
        if (auto r = visitCondition(i->getCond(), i)) return r;
        return visit(*kept);
      }
    }
    if (const auto* d = dyn_cast<CXXDefaultArgExpr>(s)) return visit(d->getExpr());
    if (const auto* d = dyn_cast<CXXDefaultInitExpr>(s)) return visit(d->getExpr());
    if (const auto* c = dyn_cast<ImplicitCastExpr>(s); c && !c->isPartOfExplicitCast() &&
        !(c->getType()->isBooleanType() && condition(parent, s))) {
      const auto* sub = c->getSubExpr();
      if (auto r = conversion(*c, sub->getType(), c->getType(), sub)) return r;
    }
    // Compound assignment converts the result back without an ImplicitCastExpr.
    if (const auto* c = dyn_cast<CompoundAssignOperator>(s))
      if (auto r = conversion(*c, c->getComputationResultType(), c->getLHS()->getType(), nullptr)) return r;
    for (const Stmt* child : s->children())
      if (auto r = visit(child, s)) return r;
    return {};
  }
};
}  // namespace

std::optional<std::string> strictConversionProblem(const FunctionDecl& fd) {
  Check check{fd.getASTContext()};
  if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd))
    for (const auto* init : ctor->inits())
      if (auto r = check.visit(init->getInit())) return r;
  return check.visit(fd.getBody());
}
}  // namespace pork
