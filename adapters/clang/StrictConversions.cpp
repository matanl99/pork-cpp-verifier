// STN-19: optional source-level checks, independent of Silver's range proofs.
#include "StrictConversions.hpp"
#include "LibraryOrigin.hpp"
#include <clang/AST/ASTContext.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/ExprConcepts.h>
#include <clang/AST/DeclTemplate.h>
#include <llvm/ADT/SmallPtrSet.h>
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
  llvm::SmallPtrSet<const void*, 32> seen{};

  bool system(const Decl* d) const {
    const SourceManager& sm = ctx.getSourceManager();
    return d != nullptr && pork::library::systemCodeAt(*d, sm.getExpansionLoc(d->getLocation()));
  }

  // The bits a stored value is known to fit in, step by step: a
  // constant's, a mask's (`u & 7u`), a conversion's only when it keeps
  // the value's range, else the type's. An explicit cast says nothing
  // about a field's width.
  struct Bits {
    unsigned bits = 0;
    bool isSigned = false;
  };
  std::optional<Bits> ofType(QualType type) const {
    if (type.isNull() || type->isDependentType() || !type->isIntegralOrEnumerationType()) return std::nullopt;
    if (type->isBooleanType()) return Bits{1, false};
    bool sign = type->isSignedIntegerOrEnumerationType();
    return Bits{ctx.getIntWidth(type) - unsigned(sign), sign};
  }
  static bool fitsIn(Bits k, Bits t) { return (!k.isSigned || t.isSigned) && k.bits <= t.bits; }
  std::optional<Bits> known(const Expr* e, QualType type) {
    if (e == nullptr || e->isValueDependent()) return ofType(type);
    e = e->IgnoreParens();
    APValue v;
    if (e->isCXX11ConstantExpr(ctx, &v) && v.isInt()) {
      const auto& i = v.getInt();
      if (i.isNegative()) return Bits{unsigned(i.getSignificantBits()) - 1, true};
      return Bits{i.getActiveBits(), false};
    }
    if (const auto* d = dyn_cast<CXXDefaultInitExpr>(e)) return known(d->getExpr(), d->getExpr()->getType());
    if (const auto* il = dyn_cast<InitListExpr>(e); il != nullptr && il->getNumInits() == 1 && !il->getType()->isRecordType())
      return known(il->getInit(0), il->getInit(0)->getType());
    if (const auto* c = dyn_cast<CastExpr>(e)) {
      std::optional<Bits> t = ofType(c->getType());
      std::optional<Bits> k = known(c->getSubExpr(), c->getSubExpr()->getType());
      if (t && k && fitsIn(*k, *t)) return k;
      return t;
    }
    if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->getOpcode() == BO_And)
      for (const Expr* side : {b->getLHS(), b->getRHS()}) {
        APValue m;
        if (!side->isValueDependent() && side->isCXX11ConstantExpr(ctx, &m) && m.isInt() && !m.getInt().isNegative())
          return Bits{m.getInt().getActiveBits(), false};
      }
    return ofType(type.isNull() ? e->getType() : type);
  }

  // A value stored into a bit-field keeps only the field's width.
  Problem bitField(const Expr& at, const FieldDecl& f, const Expr* value, QualType from) {
    if (!f.isBitField() || f.getBitWidth()->isValueDependent() || f.getType()->isBooleanType()) return {};
    std::optional<Bits> k = known(value, from);
    if (!k) return {};
    unsigned width = f.getBitWidthValue();
    bool signedTo = f.getType()->isSignedIntegerOrEnumerationType();
    if ((!k->isSigned || signedTo) && k->bits <= width - unsigned(signedTo)) return {};
    auto line = ctx.getSourceManager().getExpansionLineNumber(at.getExprLoc());
    std::string name = from.isNull() ? std::string("a value") : "'" + from.getAsString(ctx.getPrintingPolicy()) + "'";
    return "implicit conversion from " + name + " to the " + std::to_string(width) + "-bit field '" +
           f.getNameAsString() + "' may lose value at line " + std::to_string(line) + " (STN-19, --stone-strict)";
  }

  // The bit-fields an assignment may store into: through ?:, a comma, a
  // structured binding.
  void bitFields(const Expr* e, std::vector<const FieldDecl*>& out) {
    if (e == nullptr) return;
    e = e->IgnoreParens();
    if (const auto* c = dyn_cast<AbstractConditionalOperator>(e)) {
      bitFields(c->getTrueExpr(), out);
      bitFields(c->getFalseExpr(), out);
      return;
    }
    if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->getOpcode() == BO_Comma) {
      bitFields(b->getRHS(), out);
      return;
    }
    if (const auto* d = dyn_cast<DeclRefExpr>(e))
      if (const auto* bd = dyn_cast<BindingDecl>(d->getDecl())) {
        bitFields(bd->getBinding(), out);
        return;
      }
    if (const FieldDecl* f = e->getSourceBitField()) out.push_back(f);
  }

  // The value an initializer stores, before its conversion to the field.
  static std::pair<const Expr*, QualType> stored(const Expr* e) {
    e = e->IgnoreParens();
    if (const auto* c = dyn_cast<ImplicitCastExpr>(e); c != nullptr && !c->isPartOfExplicitCast())
      return {c->getSubExpr(), c->getSubExpr()->getType()};
    return {e, e->getType()};
  }

  Problem initField(const FieldDecl& f, const Expr* init) {
    if (!f.isBitField() || init == nullptr) return {};
    auto [v, from] = stored(init);
    return bitField(*init, f, v, from);
  }

  // What a constructor that the compiler writes (implicit or = default)
  // runs: the default member initializers and the members' constructors.
  Problem construct(const CXXConstructExpr& c) {
    const CXXConstructorDecl* ctor = c.getConstructor();
    if (ctor == nullptr || system(ctor) || !seen.insert(ctor).second) return {};
    if (!ctor->isDefaulted() && !ctor->isImplicit()) return {};
    for (const CXXCtorInitializer* init : ctor->inits())
      if (auto r = memberInit(*init)) return r;
    return {};
  }

  // A member initializer: its expression, and the store into a bit-field.
  Problem memberInit(const CXXCtorInitializer& init) {
    if (auto r = visit(init.getInit())) return r;
    if (const FieldDecl* f = init.getMember()) return initField(*f, init.getInit());
    return {};
  }

  // Aggregate initialization, with braces or parentheses: the bases come
  // first, then the fields; a union initializes one field.
  Problem aggregate(QualType type, llvm::ArrayRef<Expr*> inits, const FieldDecl* unionField) {
    if (type.isNull() || type->isDependentType()) return {};
    const RecordDecl* rd = type->getAsRecordDecl();
    if (rd == nullptr || (rd = rd->getDefinition()) == nullptr) return {};
    if (rd->isUnion()) {
      if (unionField != nullptr && !inits.empty()) return initField(*unionField, inits[0]);
      return {};
    }
    unsigned k = 0;
    if (const auto* cxx = dyn_cast<CXXRecordDecl>(rd)) k = cxx->getNumBases();
    for (const FieldDecl* f : rd->fields()) {
      if (f->isUnnamedBitField()) continue;
      if (k >= inits.size()) break;
      if (auto r = initField(*f, inits[k++])) return r;
    }
    return {};
  }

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
    // Only the branch that runs: the condition is a choice at compile time.
    if (const auto* i = dyn_cast<IfStmt>(s); i && i->isConstexpr()) {
      if (auto kept = i->getNondiscardedCase(ctx)) {
        if (auto r = visit(i->getInit())) return r;
        if (auto r = visit(i->getConditionVariableDeclStmt())) return r;
        return visit(*kept);
      }
    }
    if (const auto* d = dyn_cast<CXXDefaultArgExpr>(s)) return visit(d->getExpr());
    if (const auto* d = dyn_cast<CXXDefaultInitExpr>(s)) return visit(d->getExpr());
    if (const auto* c = dyn_cast<CXXConstructExpr>(s))
      if (auto r = construct(*c)) return r;
    // A bit-field keeps only its width: no ImplicitCastExpr shows it.
    if (const auto* b = dyn_cast<BinaryOperator>(s); b != nullptr && b->isAssignmentOp()) {
      std::vector<const FieldDecl*> fields;
      bitFields(b->getLHS(), fields);
      for (const FieldDecl* f : fields) {
        QualType from;
        const Expr* value = nullptr;
        if (const auto* ca = dyn_cast<CompoundAssignOperator>(b)) from = ca->getComputationResultType();
        else std::tie(value, from) = stored(b->getRHS());
        if (auto r = bitField(*b, *f, value, from)) return r;
      }
    }
    if (const auto* u = dyn_cast<UnaryOperator>(s); u != nullptr && u->isIncrementDecrementOp()) {
      std::vector<const FieldDecl*> fields;
      bitFields(u->getSubExpr(), fields);
      for (const FieldDecl* f : fields)
        if (auto r = bitField(*u, *f, nullptr, ctx.IntTy)) return r;
    }
    if (const auto* il = dyn_cast<InitListExpr>(s))
      if (auto r = aggregate(il->getType(), il->inits(), il->getInitializedFieldInUnion())) return r;
    if (const auto* pl = dyn_cast<CXXParenListInitExpr>(s))
      if (auto r = aggregate(pl->getType(), pl->getInitExprs(), pl->getInitializedFieldInUnion())) return r;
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

bool integerRangeFits(ASTContext& ctx, QualType from, QualType to) {
  // isIntegerType also includes unscoped enums. Only built-in integers
  // participate here, with the same target widths and sign checks as STN-19.
  return from->isBuiltinType() && from->isIntegerType() && to->isBuiltinType() && to->isIntegerType() &&
         fitsType(ctx, from, to);
}

std::optional<std::string> strictConversionProblem(const FunctionDecl& fd) {
  Check check{fd.getASTContext()};
  if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd))
    for (const auto* init : ctor->inits())
      if (auto r = check.memberInit(*init)) return r;
  return check.visit(fd.getBody());
}
}  // namespace pork
