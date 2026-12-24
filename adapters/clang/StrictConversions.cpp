// STN-19: optional source-level checks, independent of Silver's range proofs.
#include "StrictConversions.hpp"
#include <clang/AST/ASTContext.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/ExprConcepts.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/DynamicRecursiveASTVisitor.h>
#include <clang/AST/TypeLoc.h>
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

// The expressions inside a written type: array bounds, template arguments,
// decltype, typeof (the outermost ones; visit walks them).
std::vector<const Expr*> typeExprs(TypeLoc tl) {
  struct Finder : DynamicRecursiveASTVisitor {
    std::vector<const Expr*> out;
    bool TraverseStmt(Stmt* s) override {
      if (const auto* e = dyn_cast_or_null<Expr>(s)) out.push_back(e);
      return true;
    }
  } f;
  if (!tl.isNull()) f.TraverseTypeLoc(tl);
  return std::move(f.out);
}

struct Check {
  ASTContext& ctx;
  llvm::SmallPtrSet<const void*, 32> seen{};

  // The standard library's own declarations are the platform's (npos = -1).
  bool system(const Decl* d) const {
    const SourceManager& sm = ctx.getSourceManager();
    return d != nullptr && sm.isInSystemHeader(sm.getExpansionLoc(d->getLocation()));
  }

  // A value stored into a bit-field keeps only the field's width.
  Problem bitField(const Expr& at, const FieldDecl& f, const Expr* value, QualType from) {
    if (!f.isBitField() || f.getBitWidth()->isValueDependent() || from.isNull() || from->isDependentType() ||
        !from->isIntegerType())
      return {};
    unsigned width = f.getBitWidthValue();
    bool signedTo = f.getType()->isSignedIntegerOrEnumerationType();
    if (f.getType()->isBooleanType()) return {};
    if (value != nullptr && !value->isValueDependent()) {
      APValue v;
      if (value->isCXX11ConstantExpr(ctx, &v) && v.isInt()) {
        const auto& i = v.getInt();
        bool fits = i.isNegative() ? signedTo && i.isSignedIntN(width)
                                   : i.getActiveBits() <= width - unsigned(signedTo);
        if (fits) return {};
      }
    }
    bool signedFrom = from->isSignedIntegerOrEnumerationType();
    unsigned bits = from->isBooleanType() ? 1 : ctx.getIntWidth(from) - unsigned(signedFrom);
    if ((!signedFrom || signedTo) && bits <= width - unsigned(signedTo)) return {};
    auto line = ctx.getSourceManager().getExpansionLineNumber(at.getExprLoc());
    return "implicit conversion from '" + from.getAsString(ctx.getPrintingPolicy()) + "' to the " +
           std::to_string(width) + "-bit field '" + f.getNameAsString() + "' may lose value at line " +
           std::to_string(line) + " (STN-19, --stone-strict)";
  }

  static const FieldDecl* bitFieldOf(const Expr* e) {
    if (e == nullptr) return nullptr;
    if (const auto* f = e->getSourceBitField()) return f;
    return nullptr;
  }

  // The value an initializer stores, before its conversion to the field's type.
  // An explicit cast to the field's type (or narrower) says it.
  static std::pair<const Expr*, QualType> stored(const Expr* e) {
    e = e->IgnoreParens();
    if (isa<ExplicitCastExpr>(e)) return {nullptr, QualType()};
    if (const auto* c = dyn_cast<ImplicitCastExpr>(e); c != nullptr && !c->isPartOfExplicitCast())
      return {c->getSubExpr(), c->getSubExpr()->getType()};
    return {e, e->getType()};
  }

  Problem typeLoc(TypeLoc tl) {
    for (const Expr* e : typeExprs(tl))
      if (auto r = visit(e)) return r;
    return {};
  }
  Problem typeSource(const TypeSourceInfo* tsi) { return tsi != nullptr ? typeLoc(tsi->getTypeLoc()) : Problem{}; }

  // The types of a record the function uses: its fields' written types
  // (an instance's are substituted), its bases, recursively.
  Problem record(const RecordDecl* rd) {
    if (rd == nullptr || !(rd = rd->getDefinition()) || system(rd) || !seen.insert(rd).second) return {};
    for (const FieldDecl* f : rd->fields()) {
      if (auto r = typeSource(f->getTypeSourceInfo())) return r;
      if (auto r = type(f->getType())) return r;
    }
    if (const auto* cxx = dyn_cast<CXXRecordDecl>(rd))
      for (const CXXBaseSpecifier& b : cxx->bases())
        if (auto r = type(b.getType())) return r;
    return {};
  }
  Problem type(QualType t) {
    if (t.isNull()) return {};
    t = t.getNonReferenceType();
    while (const auto* a = ctx.getAsArrayType(t)) t = a->getElementType();
    return record(t->getAsRecordDecl());
  }

  // What a constructor that the compiler writes (implicit or = default)
  // runs: the default member initializers and the members' constructors.
  Problem construct(const CXXConstructExpr& c) {
    const CXXConstructorDecl* ctor = c.getConstructor();
    // Its own key: callee() marks the constructor as a function.
    if (ctor == nullptr || system(ctor) || !seen.insert(reinterpret_cast<const char*>(ctor) + 1).second) return {};
    if (!ctor->isDefaulted() && !ctor->isImplicit()) return {};
    for (const CXXCtorInitializer* init : ctor->inits())
      if (auto r = memberInit(*init)) return r;
    return {};
  }

  // A member initializer: its expression, and the store into a bit-field.
  Problem memberInit(const CXXCtorInitializer& init) {
    if (auto r = visit(init.getInit())) return r;
    if (const FieldDecl* f = init.getMember(); f != nullptr && f->isBitField()) {
      auto [v, from] = stored(init.getInit());
      if (auto r = bitField(*init.getInit(), *f, v, from)) return r;
    }
    return {};
  }

  // A declaration the function reads whose value is fixed at compile time
  // outside it: a constant variable's initializer, an enumerator's.
  Problem referenced(const Decl* d) {
    if (d == nullptr || !isa<VarDecl, EnumConstantDecl>(d) || system(d) || !seen.insert(d).second) return {};
    if (const auto* v = dyn_cast<VarDecl>(d); v != nullptr && !v->isLocalVarDeclOrParm()) {
      if (const Expr* init = v->getInit()) return visit(init);
      return {};
    }
    if (const auto* e = dyn_cast<EnumConstantDecl>(d)) return visit(e->getInitExpr());
    return {};
  }

  // A consteval function runs at compile time; what it computes is the
  // caller's value. A function template's constraint and default template
  // arguments choose what is called.
  Problem callee(const FunctionDecl* fd);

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
    if (!s) return {};
    // The operand of sizeof is not run, but a type written in it is made.
    if (const auto* u = dyn_cast<UnaryExprOrTypeTraitExpr>(s))
      return u->isArgumentType() ? typeSource(u->getArgumentTypeInfo()) : Problem{};
    if (isa<CXXNoexceptExpr, RequiresExpr>(s)) return {};
    if (const auto* ds = dyn_cast<DeclStmt>(s))
      for (const Decl* d : ds->decls()) {
        if (const auto* dd = dyn_cast<DeclaratorDecl>(d))
          if (auto r = typeSource(dd->getTypeSourceInfo())) return r;
        if (const auto* v = dyn_cast<VarDecl>(d))
          if (auto r = type(v->getType())) return r;
        if (const auto* td = dyn_cast<TypedefNameDecl>(d))
          if (auto r = typeSource(td->getTypeSourceInfo())) return r;
        if (const auto* ed = dyn_cast<EnumDecl>(d))
          for (const EnumConstantDecl* e : ed->enumerators())
            if (auto r = visit(e->getInitExpr())) return r;
      }
    if (const auto* e = dyn_cast<ExplicitCastExpr>(s))
      if (auto r = typeSource(e->getTypeInfoAsWritten())) return r;
    if (const auto* e = dyn_cast<CXXTemporaryObjectExpr>(s))
      if (auto r = typeSource(e->getTypeSourceInfo())) return r;
    if (const auto* e = dyn_cast<CXXUnresolvedConstructExpr>(s))
      if (auto r = typeSource(e->getTypeSourceInfo())) return r;
    if (const auto* d = dyn_cast<DeclRefExpr>(s)) {
      for (const TemplateArgumentLoc& a : d->template_arguments()) {
        if (a.getArgument().getKind() == TemplateArgument::Expression)
          if (auto r = visit(a.getSourceExpression())) return r;
        if (a.getArgument().getKind() == TemplateArgument::Type)
          if (auto r = typeSource(a.getTypeSourceInfo())) return r;
      }
      if (auto r = referenced(d->getDecl())) return r;
      if (const auto* fd = dyn_cast<FunctionDecl>(d->getDecl()))
        if (auto r = callee(fd)) return r;
    }
    if (const auto* m = dyn_cast<MemberExpr>(s))
      if (auto r = referenced(m->getMemberDecl())) return r;
    // A member call, an operator: the function called.
    if (const auto* c = dyn_cast<CallExpr>(s))
      if (auto r = callee(c->getDirectCallee())) return r;
    if (const auto* c = dyn_cast<CXXConstructExpr>(s))
      if (auto r = callee(c->getConstructor())) return r;
    if (const auto* c = dyn_cast<CXXConstructExpr>(s))
      if (auto r = construct(*c)) return r;
    // A bit-field keeps only its width: no ImplicitCastExpr shows it.
    if (const auto* b = dyn_cast<BinaryOperator>(s); b != nullptr && b->isAssignmentOp())
      if (const FieldDecl* f = bitFieldOf(b->getLHS())) {
        QualType from = b->getRHS()->getType();
        const Expr* value = b->getRHS();
        if (const auto* ca = dyn_cast<CompoundAssignOperator>(b)) from = ca->getComputationResultType(), value = nullptr;
        else std::tie(value, from) = stored(b->getRHS());
        if (auto r = bitField(*b, *f, value, from)) return r;
      }
    if (const auto* u = dyn_cast<UnaryOperator>(s); u != nullptr && u->isIncrementDecrementOp())
      if (const FieldDecl* f = bitFieldOf(u->getSubExpr()))
        if (auto r = bitField(*u, *f, nullptr, ctx.IntTy)) return r;
    // Aggregate initialization, with braces or parentheses.
    std::optional<llvm::ArrayRef<Expr*>> inits;
    QualType initType;
    if (const auto* il = dyn_cast<InitListExpr>(s))
      inits = il->inits(), initType = il->getType();
    else if (const auto* pl = dyn_cast<CXXParenListInitExpr>(s))
      inits = pl->getInitExprs(), initType = pl->getType();
    if (inits && !initType->isDependentType())
      if (const RecordDecl* rd = initType->getAsRecordDecl(); rd != nullptr && !rd->isUnion()) {
        unsigned k = 0;
        for (const FieldDecl* f : rd->fields()) {
          if (f->isUnnamedBitField()) continue;
          if (k >= inits->size()) break;
          const Expr* init = (*inits)[k++];
          if (f->isBitField()) {
            auto [v, from] = stored(init);
            if (auto r = bitField(*init, *f, v, from)) return r;
          }
        }
      }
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

Problem Check::callee(const FunctionDecl* fd) {
  if (fd == nullptr || system(fd) || !seen.insert(fd).second) return {};
  if (fd->isConsteval()) {
    const FunctionDecl* def = nullptr;
    if (fd->hasBody(def) && def != nullptr && (def == fd || seen.insert(def).second)) {
      if (const auto* ctor = dyn_cast<CXXConstructorDecl>(def))
        for (const auto* init : ctor->inits())
          if (auto r = memberInit(*init)) return r;
      if (auto r = visit(def->getBody())) return r;
    }
  }
  // Template arguments in the template's own declaration: its constraint
  // and default arguments. They are written with the parameters, so a
  // conversion of a parameter counts as of a variable.
  // Every template of the name takes part in the choice: a constraint that
  // fails because of a conversion chooses another one.
  // Also when the one chosen is no template: a template that a failed
  // constraint ruled out took part.
  const FunctionTemplateDecl* primary = fd->getPrimaryTemplate();
  const NamedDecl* named = primary != nullptr ? static_cast<const NamedDecl*>(primary) : fd;
  std::vector<const FunctionTemplateDecl*> templates;
  if (primary != nullptr) templates.push_back(primary);
  if (named->getDeclName().isIdentifier() || named->getDeclName().getNameKind() == DeclarationName::CXXOperatorName)
    for (const NamedDecl* d : named->getDeclContext()->getRedeclContext()->lookup(named->getDeclName()))
      if (const auto* t = dyn_cast<FunctionTemplateDecl>(d->getUnderlyingDecl()); t != nullptr && t != primary)
        templates.push_back(t);
  for (const FunctionTemplateDecl* t : templates) {
    if (system(t) || !seen.insert(t).second) continue;
    for (const RedeclarableTemplateDecl* rt : t->redecls()) {
      const auto* r = cast<FunctionTemplateDecl>(rt);
      if (const TemplateParameterList* params = r->getTemplateParameters()) {
        if (const Expr* req = params->getRequiresClause())
          if (auto p = visit(req)) return p;
        for (const NamedDecl* p : *params)
          if (const auto* n = dyn_cast<NonTypeTemplateParmDecl>(p); n != nullptr && n->hasDefaultArgument())
            if (auto q = visit(n->getDefaultArgument().getSourceExpression())) return q;
      }
      if (const Expr* req = r->getTemplatedDecl()->getTrailingRequiresClause().ConstraintExpr)
        if (auto p = visit(req)) return p;
    }
  }
  return {};
}

std::optional<std::string> strictConversionProblem(const FunctionDecl& fd) {
  Check check{fd.getASTContext()};
  check.seen.insert(&fd);
  if (auto r = check.type(fd.getReturnType())) return r;
  for (const ParmVarDecl* p : fd.parameters())
    if (auto r = check.type(p->getType())) return r;
  if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd))
    for (const auto* init : ctor->inits())
      if (auto r = check.memberInit(*init)) return r;
  return check.visit(fd.getBody());
}
}  // namespace pork
