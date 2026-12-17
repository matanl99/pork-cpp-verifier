#include "Crtp.hpp"

#include "LocalCheck.hpp"
#include "Facts.hpp"

#include <clang/AST/DeclTemplate.h>
#include <clang/AST/DynamicRecursiveASTVisitor.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/ExprConcepts.h>
#include <clang/AST/TypeLoc.h>
#include <clang/Basic/SourceManager.h>
#include <llvm/Support/Path.h>

#include <set>
#include <vector>

using namespace clang;

namespace pork {

namespace {

// The record a type names, through arrays (`B a[3]` holds three B).
const CXXRecordDecl* objectRecord(QualType t) {
  if (t.isNull() || t->isDependentType() || t->isReferenceType() || t->isPointerType()) return nullptr;
  while (const ArrayType* at = t->getAsArrayTypeUnsafe()) t = at->getElementType();
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  return rd == nullptr ? nullptr : rd->getCanonicalDecl();
}

// The type arguments of B that are classes deriving from B.
std::vector<const CXXRecordDecl*> crtpArguments(const CXXRecordDecl& base) {
  std::vector<const CXXRecordDecl*> out;
  const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&base);
  if (spec == nullptr || !base.hasDefinition()) return out;
  for (const TemplateArgument& a : spec->getTemplateArgs().asArray()) {
    if (a.getKind() != TemplateArgument::Type) continue;
    const CXXRecordDecl* d = a.getAsType()->getAsCXXRecordDecl();
    if (d != nullptr && d->hasDefinition() && d->getDefinition()->isDerivedFrom(base.getDefinition()))
      out.push_back(d->getCanonicalDecl());
  }
  return out;
}

}  // namespace

std::optional<CrtpCast> crtpCast(const CastExpr& c) {
  if (c.getCastKind() != CK_BaseToDerived) return std::nullopt;
  const Expr* sub = c.getSubExpr()->IgnoreParenImpCasts();
  bool pointer = c.getType()->isPointerType();
  if (const auto* u = dyn_cast<UnaryOperator>(sub); !pointer && u != nullptr && u->getOpcode() == UO_Deref)
    sub = u->getSubExpr()->IgnoreParenImpCasts();
  else if (!pointer)
    return std::nullopt;
  const auto* self = dyn_cast<CXXThisExpr>(sub);
  if (self == nullptr) return std::nullopt;
  const CXXRecordDecl* base = self->getType()->getPointeeType()->getAsCXXRecordDecl();
  QualType target = pointer ? c.getType()->getPointeeType() : c.getType();
  const CXXRecordDecl* derived = target->getAsCXXRecordDecl();
  if (base == nullptr || derived == nullptr) return std::nullopt;
  for (const CXXRecordDecl* d : crtpArguments(*base))
    if (d == derived->getCanonicalDecl()) return CrtpCast{base->getCanonicalDecl(), d};
  return std::nullopt;
}

std::string crtpKey(const CXXRecordDecl& base) { return std::string(kCrtpPrefix) + usrOf(base); }

std::map<std::string, std::string> crtpBreaks(ASTContext& ctx) {
  // The CRTP bases in the unit and their derived classes.
  struct Bases : DynamicRecursiveASTVisitor {
    Bases() { ShouldVisitTemplateInstantiations = true; }
    std::map<const CXXRecordDecl*, std::vector<const CXXRecordDecl*>> found;
    bool VisitClassTemplateSpecializationDecl(ClassTemplateSpecializationDecl* s) override {
      if (!s->isThisDeclarationADefinition() || s->isDependentContext()) return true;
      if (auto ds = crtpArguments(*s); !ds.empty()) found.try_emplace(s->getCanonicalDecl(), std::move(ds));
      return true;
    }
  } bases;
  bases.TraverseDecl(ctx.getTranslationUnitDecl());
  std::map<std::string, std::string> out;
  if (bases.found.empty()) return out;

  struct Breaks : DynamicRecursiveASTVisitor {
    ASTContext& ctx;
    const std::map<const CXXRecordDecl*, std::vector<const CXXRecordDecl*>>& bases;
    std::map<std::string, std::string>& out;
    // The initializers of base classes in an aggregate initialization (`D
    // d{{}, 2}`): the B there is part of the D.
    std::set<const Expr*> baseInits;
    Breaks(ASTContext& c, const std::map<const CXXRecordDecl*, std::vector<const CXXRecordDecl*>>& b,
           std::map<std::string, std::string>& o)
        : ctx(c), bases(b), out(o) {
      ShouldVisitTemplateInstantiations = true;
      ShouldVisitImplicitCode = true;
    }
    std::string at(SourceLocation loc) const {
      PresumedLoc p = ctx.getSourceManager().getPresumedLoc(ctx.getSourceManager().getExpansionLoc(loc));
      if (p.isInvalid()) return "";
      return " (" + llvm::sys::path::filename(p.getFilename()).str() + ":" + std::to_string(p.getLine()) + ")";
    }
    const CXXRecordDecl* crtpBase(QualType t) const {
      const CXXRecordDecl* rd = objectRecord(t);
      return rd != nullptr && bases.contains(rd) ? rd : nullptr;
    }
    void note(const CXXRecordDecl& b, const std::string& what, SourceLocation loc) {
      out.try_emplace(usrOf(b), what + at(loc));
    }
    // A B object of its own.
    void own(QualType t, const std::string& what, SourceLocation loc) {
      if (const CXXRecordDecl* b = crtpBase(t)) note(*b, what + " is a " + recordName(*b) + " of its own", loc);
    }
    // An unevaluated operand makes no object ([expr.context]): sizeof,
    // alignof, noexcept, decltype, typeid of a type that is not polymorphic,
    // requires.
    bool TraverseUnaryExprOrTypeTraitExpr(UnaryExprOrTypeTraitExpr*) override { return true; }
    bool TraverseCXXNoexceptExpr(CXXNoexceptExpr*) override { return true; }
    bool TraverseDecltypeTypeLoc(DecltypeTypeLoc, bool) override { return true; }
    bool TraverseDecltypeType(DecltypeType*, bool) override { return true; }
    bool TraverseRequiresExpr(RequiresExpr*) override { return true; }
    bool TraverseCXXTypeidExpr(CXXTypeidExpr* e) override {
      return e->isPotentiallyEvaluated() ? DynamicRecursiveASTVisitor::TraverseCXXTypeidExpr(e) : true;
    }
    bool VisitCXXRecordDecl(CXXRecordDecl* x) override {
      if (!x->isThisDeclarationADefinition() || x->isDependentContext()) return true;
      for (const CXXBaseSpecifier& s : x->bases()) {
        const CXXRecordDecl* b = objectRecord(s.getType());
        auto it = b == nullptr ? bases.end() : bases.find(b);
        if (it == bases.end()) continue;
        bool ok = false;
        for (const CXXRecordDecl* d : it->second)
          ok = ok || x->getCanonicalDecl() == d || x->isDerivedFrom(d->getDefinition());
        if (!ok) note(*b, "'" + recordName(*x) + "' derives from it", x->getLocation());
      }
      // B's own constructors and destructor run while no D exists: *this
      // is not a D there, so they may only use its fields.
      if (bases.contains(x->getCanonicalDecl()))
        for (const Decl* d : x->decls()) {
          const auto* m = dyn_cast<CXXMethodDecl>(d);
          if (const auto* t = dyn_cast<FunctionTemplateDecl>(d)) m = dyn_cast<CXXMethodDecl>(t->getTemplatedDecl());
          if (m == nullptr || !isa<CXXConstructorDecl, CXXDestructorDecl>(m) || !m->hasBody()) continue;
          if (usesThisBeyondFields(*m))
            note(*x, "its " + std::string(isa<CXXDestructorDecl>(m) ? "destructor" : "constructor") +
                         " uses *this for more than its fields, while it is no " + recordName(*bases.at(x->getCanonicalDecl()).front()),
                 m->getLocation());
        }
      return true;
    }
    static bool usesThisBeyondFields(const CXXMethodDecl& m) {
      struct Uses : DynamicRecursiveASTVisitor {
        std::set<const CXXThisExpr*> fieldBases;
        bool other = false;
        bool VisitMemberExpr(MemberExpr* me) override {
          if (const auto* t = dyn_cast<CXXThisExpr>(me->getBase()->IgnoreParenImpCasts());
              t != nullptr && isa<FieldDecl>(me->getMemberDecl()))
            fieldBases.insert(t);
          return true;
        }
        bool VisitCXXThisExpr(CXXThisExpr* t) override {
          other = other || !fieldBases.contains(t);
          return true;
        }
      } uses;
      if (const auto* c = dyn_cast<CXXConstructorDecl>(&m))
        for (const CXXCtorInitializer* i : c->inits())
          if (i->getInit() != nullptr) uses.TraverseStmt(i->getInit());
      uses.TraverseStmt(m.getBody());
      return uses.other;
    }
    bool VisitVarDecl(VarDecl* v) override {
      if (!v->getDeclContext()->isDependentContext()) own(v->getType(), "'" + v->getNameAsString() + "'", v->getLocation());
      return true;
    }
    bool VisitFieldDecl(FieldDecl* f) override {
      if (!f->getParent()->isDependentContext()) own(f->getType(), "field '" + f->getNameAsString() + "'", f->getLocation());
      return true;
    }
    bool VisitFunctionDecl(FunctionDecl* f) override {
      // Only a definition makes its result; a declaration alone (std::declval,
      // for unevaluated operands) makes none, and a call is seen as such.
      if (!f->isDependentContext() && f->doesThisDeclarationHaveABody())
        own(f->getReturnType(), "the result of '" + f->getNameAsString() + "'", f->getLocation());
      return true;
    }
    bool VisitInitListExpr(InitListExpr* l) override {
      // A list has a syntactic and a semantic form (with the omitted
      // initializers); a base's initializer in either is part of the D.
      for (const InitListExpr* form : {l, l->getSyntacticForm(), l->getSemanticForm()}) {
        if (form == nullptr) continue;
        const CXXRecordDecl* r = form->getType()->getAsCXXRecordDecl();
        if (r == nullptr || !r->hasDefinition()) continue;
        for (unsigned i = 0; i < form->getNumInits() && i < r->getNumBases(); ++i)
          if (const Expr* e = form->getInit(i)) {
            baseInits.insert(e);
            baseInits.insert(e->IgnoreImplicit());
            if (const auto* inner = dyn_cast<InitListExpr>(e->IgnoreImplicit())) {
              if (inner->getSyntacticForm() != nullptr) baseInits.insert(inner->getSyntacticForm());
              if (inner->getSemanticForm() != nullptr) baseInits.insert(inner->getSemanticForm());
            }
          }
      }
      if (!baseInits.contains(l)) own(l->getType(), "a list initialization", l->getBeginLoc());
      return true;
    }
    bool VisitCXXConstructExpr(CXXConstructExpr* c) override {
      if (c->getConstructionKind() == CXXConstructionKind::Complete && !baseInits.contains(c))
        own(c->getType(), "a constructed object", c->getBeginLoc());
      return true;
    }
    bool VisitImplicitValueInitExpr(ImplicitValueInitExpr* e) override {
      if (!baseInits.contains(e)) own(e->getType(), "a value-initialized object", e->getBeginLoc());
      return true;
    }
    bool VisitMaterializeTemporaryExpr(MaterializeTemporaryExpr* e) override {
      own(e->getType(), "a temporary", e->getBeginLoc());
      return true;
    }
    bool VisitCompoundLiteralExpr(CompoundLiteralExpr* e) override {
      own(e->getType(), "a compound literal", e->getBeginLoc());
      return true;
    }
    bool VisitCXXNewExpr(CXXNewExpr* e) override {
      own(e->getAllocatedType(), "a new-expression", e->getBeginLoc());
      return true;
    }
    bool VisitCallExpr(CallExpr* e) override {
      if (!baseInits.contains(e) && e->isPRValue()) own(e->getType(), "the result of a call", e->getBeginLoc());
      return true;
    }
  } breaks(ctx, bases.found, out);
  breaks.TraverseDecl(ctx.getTranslationUnitDecl());
  return out;
}

}  // namespace pork
