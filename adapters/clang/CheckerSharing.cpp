// Checker's rules for const, shared owners, read views, formatted output, dispatch, polymorphism.
#include "Atomics.hpp"
#include "MutableLambda.hpp"
#include "LibraryOrigin.hpp"
#include "Checker.hpp"
#include "LiteralSuffix.hpp"
#include "PlainChar.hpp"
#include "StdFunctionParameters.hpp"
#include "StrictConversions.hpp"
#include "Lookup.hpp"

using namespace clang;

namespace pork::localcheck {

// STN-70: grunt const. En const-metod i en std-typ som ger en icke-const
// T& eller T* (unique_ptr::operator*/->/get) släpper igenom skrivningar
// genom ett const-objekt, som pork annars låter C++ stoppa. Genom ett
// const-objekt godtas bara läsande användning av resultatet.
Reason Checker::shallowConst(const CallParts& c) {
  const auto* md = dyn_cast<CXXMethodDecl>(c.callee);
  if (md == nullptr || !md->isConst() || c.object == nullptr || c.call == nullptr) return std::nullopt;
  // STN-173: en S-medlem i en egen vytyp ger åtkomst som S:s
  // (`const lib::Vector<int> w; w[0] = 2;` som med en const std::span<int>).
  bool viewMember = false;
  if (auto v = viewOf(*md->getParent(), types_.trust()); v && matchesViewMember(*md, *v)) viewMember = true;
  if (!viewMember && pork::library::projectDeclaration(*md)) return std::nullopt;
  QualType rt = md->getReturnType();
  bool access = rt->isLValueReferenceType() || rt->isPointerType();
  if (access && rt->getPointeeType().isConstQualified()) return std::nullopt;
  // STN-123: en skrivbar vy som värde (begin(), first()) ur ett const-objekt.
  bool view = !access && types_.writableView(rt);
  if (!access && !view) return std::nullopt;
  // Objektet före clangs implicita const-konvertering för const-metoden.
  const Expr* obj = c.object->IgnoreParens();
  for (const auto* ic = dyn_cast<ImplicitCastExpr>(obj); ic != nullptr && ic->getCastKind() == CK_NoOp;
       ic = dyn_cast<ImplicitCastExpr>(obj))
    obj = ic->getSubExpr()->IgnoreParens();
  QualType ot = obj->getType();
  if (c.arrow && ot->isPointerType()) ot = ot->getPointeeType();
  // a member of the object behind a std::shared_ptr (`p->u`,
  // `(*p).u`) is read only as well (STN-88): its const is as shallow.
  bool shared = !ot.isConstQualified() && throughSharedOwner(obj);
  if (!ot.isConstQualified() && !readView(obj) && !shared) return std::nullopt;
  // Ett tomt objekt (niebloiden std::ranges::sort, vars resultat för en
  // std::array är en pekare) har inget som resultatet kan peka in i.
  if (const CXXRecordDecl* ord = ot->getAsCXXRecordDecl(); ord != nullptr && ord->hasDefinition() && ord->isEmpty())
    return std::nullopt;
  // En vy ur något som självt inte är en skrivbar vy (const vector,
  // niebloid-objektet i std::ranges) ger inte skrivåtkomst via const.
  if (view && !types_.writableView(ot)) return std::nullopt;
  if (view) {
    if (readOnlyViewUse(c.call)) return std::nullopt;
    return "writable view through a const " + types_.typeName(ot.getUnqualifiedType()) +
           " (its const is shallow; only reads are allowed)";
  }
  if (readOnlyUse(c.call)) return std::nullopt;
  // STN-236: a member that is not itself an owner is written as the object
  // is (sharedAccess); one that holds an owner stays read only.
  if (shared && !holdsTrackedOwner(ot)) return std::nullopt;
  if (shared)
    return "writable access through " + types_.typeName(ot.getUnqualifiedType()) +
           " in an object of shared ownership (it holds an owner whose emptiness other owners would not see; "
           "only reads are allowed, STN-88, STN-236)";
  if (!ot.isConstQualified())
    return "writable access through a view read from a const object (only reads are allowed)";
  return "writable access through a const " + types_.typeName(ot.getUnqualifiedType()) +
         " (its const is shallow; only reads are allowed)";
}

// e is a member (or an element of an array member) of the object
// behind a std::shared_ptr: `p->m`, `(*p).m`, `p.get()->m`, nested.
bool Checker::sharedDeref(const Expr* e) {
  e = e->IgnoreParenImpCasts();
  auto owner = [](const Expr* o) {
    return o != nullptr && (isSharedOwnerType(o->IgnoreParenImpCasts()->getType().getNonReferenceType()) ||
                            isSharedOwnerType(sharedOwnerObject(o)->getType().getNonReferenceType()));
  };
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e);
      oc != nullptr && (oc->getOperator() == OO_Arrow || oc->getOperator() == OO_Star) && oc->getNumArgs() >= 1)
    return owner(oc->getArg(0));
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e);
      mc != nullptr && mc->getMethodDecl() != nullptr && mc->getMethodDecl()->getNameAsString() == "get")
    return owner(mc->getImplicitObjectArgument());
  return false;
}

bool Checker::throughSharedOwner(const Expr* e) {
  for (;;) {
    e = e->IgnoreParenImpCasts();
    if (const auto* m = dyn_cast<MemberExpr>(e)) {
      if (m->isArrow()) return sharedDeref(m->getBase());
      e = m->getBase();
    } else if (const auto* a = dyn_cast<ArraySubscriptExpr>(e); a != nullptr && !a->getBase()->getType()->isPointerType()) {
      e = a->getBase();
    } else if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) {
      const auto* ic = dyn_cast<ImplicitCastExpr>(a->getBase());
      if (ic == nullptr || ic->getCastKind() != CK_ArrayToPointerDecay) return false;
      e = ic->getSubExpr();
    } else {
      return sharedDeref(e);
    }
  }
}

// STN-88: the object behind a std::shared_ptr is shared by every copy, so
// `*p`, `p->` and `p.get()` give read access only, whether p is const or
// not (as through a const std::unique_ptr, STN-70). A conversion from
// another std::shared_ptr or std::unique_ptr shall keep the type (ignoring
// cv): no casts between classes yet.
Reason Checker::sharedAccess(const CallParts& c) {
  const auto* md = dyn_cast<CXXMethodDecl>(c.callee);
  if (md == nullptr || pork::library::projectDeclaration(*md))
    return std::nullopt;
  if (const auto* ctor = dyn_cast<CXXConstructorDecl>(md); ctor != nullptr || md->getOverloadedOperator() == OO_Equal) {
    if (!isSharedOwnerType(md->getASTContext().getCanonicalTagType(md->getParent()))) return std::nullopt;
    QualType to = sharedElement(md->getASTContext().getCanonicalTagType(md->getParent()));
    for (const Expr* a : c.args) {
      if (a == nullptr) continue;
      QualType from = a->getType().getNonReferenceType();
      if (!isSharedOwnerType(from) && !isUniquePtrType(from)) continue;
      QualType el = sharedElement(from);
      if (to.isNull() || el.isNull() ||
          !md->getASTContext().hasSameUnqualifiedType(to.getCanonicalType(), el.getCanonicalType()) ||
          (el.isConstQualified() && !to.isConstQualified()))
        return "converts the owned object of " + types_.typeName(from.getUnqualifiedType()) + " to " +
               types_.typeName(to) + " (STN-88: only the same type, or adding const)";
    }
    return std::nullopt;
  }
  if (c.object == nullptr || c.call == nullptr) return std::nullopt;
  // libstdc++ declares operator* and get() in the bases: the object
  // before clang's conversion to the base.
  QualType ot = c.object->IgnoreParenImpCasts()->getType();
  if (c.arrow && ot->isPointerType()) ot = ot->getPointeeType();
  if (!isSharedOwnerType(ot)) return std::nullopt;
  std::string n = md->getNameAsString();
  if (md->getOverloadedOperator() != OO_Star && md->getOverloadedOperator() != OO_Arrow && n != "get")
    return std::nullopt;
  QualType rt = md->getReturnType();
  if (!(rt->isLValueReferenceType() || rt->isPointerType()) || rt->getPointeeType().isConstQualified())
    return std::nullopt;
  if (readOnlyUse(c.call)) return std::nullopt;
  // STN-236: the object behind every std::shared_ptr<T> of one T is one
  // place for the loan model, so a write through one owner ends the loans
  // through the others. Not when T holds an owner: whether that is empty is
  // followed per path (STN-89), which another owner's write does not reach.
  QualType el = sharedElement(ot);
  if (el.isNull() || el.isConstQualified() || holdsTrackedOwner(el))
    return "writes through shared ownership (" + types_.typeName(ot.getUnqualifiedType()) +
           ": " + (el.isNull() ? std::string("other owners may read the object") : types_.typeName(el.getUnqualifiedType()) +
           " holds an owner whose emptiness other owners would not see") +
           "; only reads are allowed, STN-88, STN-236)";
  // STN-238: a self-locking T locks; STN-265: an atomic counter's
  // operations do not race.
  if (effects_ != nullptr && !types_.selfLocking(el) && !atomics::counterType(el))
    effects_->sharedWrites.insert(sharedKey(el, md->getASTContext()));
  return std::nullopt;
}

// STN-236: T as the whole program names it (canonical, unqualified,
// without `struct`), the same in every translation unit.
std::string Checker::sharedKey(QualType t, const ASTContext& ctx) {
  PrintingPolicy pp(ctx.getLangOpts());
  pp.SuppressTagKeyword = true;
  return t.getCanonicalType().getUnqualifiedType().getAsString(pp);
}

bool Checker::holdsTrackedOwner(QualType t, unsigned depth) {
  t = t.getNonReferenceType().getCanonicalType();
  if (depth > 12) return true;
  if (const auto* a = dyn_cast<ArrayType>(t.getTypePtr())) return holdsTrackedOwner(a->getElementType(), depth + 1);
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return false;
  rd = rd->getDefinition();
  if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd); spec != nullptr && library::inStdNamespace(*rd)) {
    std::string n = spec->getSpecializedTemplate()->getQualifiedNameAsString();
    if (n == "std::unique_ptr" || n == "std::shared_ptr" || n == "std::__shared_ptr" || n == "std::weak_ptr" ||
        n == "std::__weak_ptr" || n == "std::indirect" || n == "std::polymorphic")
      return true;
    for (const TemplateArgument& a : spec->getTemplateArgs().asArray()) {
      if (a.getKind() == TemplateArgument::Type && !a.getAsType()->isPointerType() &&
          holdsTrackedOwner(a.getAsType(), depth + 1))
        return true;
      if (a.getKind() == TemplateArgument::Pack)
        for (const TemplateArgument& p : a.pack_elements())
          if (p.getKind() == TemplateArgument::Type && holdsTrackedOwner(p.getAsType(), depth + 1)) return true;
    }
    return false;
  }
  if (library::inStdNamespace(*rd)) return false;
  for (const CXXBaseSpecifier& b : rd->bases())
    if (holdsTrackedOwner(b.getType(), depth + 1)) return true;
  for (const FieldDecl* f : rd->fields())
    if (types_.owning().owning(f) || (!f->getType()->isReferenceType() && holdsTrackedOwner(f->getType(), depth + 1)))
      return true;
  return false;
}

void Checker::sharedTargets(QualType t, std::set<std::string>& out, std::set<const Type*>& seen) {
  t = t.getNonReferenceType().getCanonicalType();
  if (const auto* a = dyn_cast<ArrayType>(t.getTypePtr())) return sharedTargets(a->getElementType(), out, seen);
  if (!seen.insert(t.getUnqualifiedType().getTypePtr()).second) return;
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return;
  rd = rd->getDefinition();
  if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd); spec != nullptr && library::inStdNamespace(*rd)) {
    std::string n = spec->getSpecializedTemplate()->getQualifiedNameAsString();
    const TemplateArgumentList& args = spec->getTemplateArgs();
    if ((n == "std::shared_ptr" || n == "std::weak_ptr" || n == "std::__shared_ptr" || n == "std::__weak_ptr") &&
        args.size() >= 1 && args[0].getKind() == TemplateArgument::Type &&
        (args[0].getAsType()->getAsCXXRecordDecl() == nullptr ||
         selfLockingMutexOf(*args[0].getAsType()->getAsCXXRecordDecl()) == nullptr) &&
        !atomics::counterType(args[0].getAsType()))  // STN-265
      out.insert(sharedKey(args[0].getAsType(), rd->getASTContext()));  // STN-238: a self-locking T locks
    for (const TemplateArgument& a : args.asArray()) {
      if (a.getKind() == TemplateArgument::Type) sharedTargets(a.getAsType(), out, seen);
      else if (a.getKind() == TemplateArgument::Pack)
        for (const TemplateArgument& p : a.pack_elements())
          if (p.getKind() == TemplateArgument::Type) sharedTargets(p.getAsType(), out, seen);
    }
    return;
  }
  for (const CXXBaseSpecifier& b : rd->bases()) sharedTargets(b.getType(), out, seen);
  for (const FieldDecl* f : rd->fields()) sharedTargets(f->getType(), out, seen);
}

// T in std::shared_ptr<T>, std::weak_ptr<T> or std::unique_ptr<T> (cv kept).
QualType Checker::sharedElement(QualType t) {
  const auto* rd = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (rd == nullptr || rd->getTemplateArgs().size() == 0 || rd->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
    return {};
  return rd->getTemplateArgs()[0].getAsType();
}

// STN-123: e är ett const-objekt (inte en temporär) av en skrivbar vytyp:
// en const-referensparameter, ett fält genom const *this, en const lokal.
// Typen för meddelandet, annars nullopt.
std::optional<QualType> Checker::constView(const Expr* e) {
  if (e == nullptr) return std::nullopt;
  const Expr* x = e->IgnoreParens();
  while (const auto* ic = dyn_cast<ImplicitCastExpr>(x)) {
    CastKind k = ic->getCastKind();
    if (k != CK_NoOp && k != CK_DerivedToBase && k != CK_UncheckedDerivedToBase) break;
    x = ic->getSubExpr()->IgnoreParens();
  }
  if (isa<MaterializeTemporaryExpr>(x) || !x->isGLValue()) return std::nullopt;
  QualType t = x->getType();
  if (readView(x)) return t.getUnqualifiedType();
  if (!t.isConstQualified() || !types_.writableView(t)) return std::nullopt;
  return t.getUnqualifiedType();
}

// STN-153: en lokal läsvy (`auto it = h.s.begin();` med const h), eller
// `++it`, `--it`, `it = x`, `it += n` på en, som ger tillbaka den.
bool Checker::readView(const Expr* e) const {
  e = stripNoOp(e);
  if (const auto* dr = dyn_cast<DeclRefExpr>(e)) {
    const auto* vd = dyn_cast<VarDecl>(dr->getDecl());
    return vd != nullptr && readViews_.contains(vd);
  }
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e); oc != nullptr && oc->getNumArgs() >= 1 && e->isGLValue()) {
    switch (oc->getOperator()) {
      case OO_PlusPlus: case OO_MinusMinus: case OO_Equal: case OO_PlusEqual: case OO_MinusEqual:
        return readView(oc->getArg(0));
      default:
        return false;
    }
  }
  return false;
}

// STN-153: blir v en lokal läsvy? En lokal (inte static, inte referens, inte
// en structured binding) av skrivbar vytyp, som inte är const.
bool Checker::becomesReadView(const VarDecl& v) {
  if (isa<ParmVarDecl, DecompositionDecl>(v) || !v.hasLocalStorage() || v.getType()->isReferenceType() ||
      v.getType().isConstQualified() || !types_.writableView(v.getType()))
    return false;
  // Bara en std-klass utan publika fält (iterator, span): allt genom den är
  // anrop, som granskas. Ett fält i en egen struct (`c.s[0] = 1`) vore det inte.
  const CXXRecordDecl* rd = v.getType()->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition() || pork::library::projectDeclaration(*rd))
    return false;
  for (const FieldDecl* f : rd->fields())
    if (f->getAccess() == AS_public) return false;
  readViews_.insert(&v);
  return true;
}

// STN-153: ett argument som kan köra kod: en klass med anropsoperator
// (lambda, funktionsobjekt) eller en pekare/referens till funktion.
bool Checker::callable(const Expr* a) {
  QualType t = a->getType().getNonReferenceType();
  if (t->isFunctionPointerType() || t->isFunctionType() || t->isMemberFunctionPointerType()) return true;
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return false;
  if (rd->isLambda()) return true;
  // a call operator also from a base, as name lookup finds it.
  DeclarationName call = rd->getASTContext().DeclarationNames.getCXXOperatorName(OO_Call);
  if (!rd->lookup(call).empty()) return true;
  return !rd->forallBases([&](const CXXRecordDecl* b) { return b->lookup(call).empty(); });
}

// STN-156: parameter types through which a callable cannot write what it is
// given: each by value or const&, and not a writable view (STN-123).
bool Checker::readingParams(const std::vector<QualType>& params) const {
  for (QualType t : params) {
    if (t->isReferenceType()) {
      if (!t->isLValueReferenceType() || !t.getNonReferenceType().isConstQualified()) return false;
      t = t.getNonReferenceType();
    }
    if (types_.writableView(t)) return false;
  }
  return true;
}

// STN-156: en lambda som inte kan skriva det den får: varje parameter i varje
// instans av anropsoperatorn tas som värde eller const&, och dess typ är
// ingen skrivbar vy (STN-123). Kroppen granskas för sig (STN-79).
bool Checker::readingLambda(const Expr* a) const {
  const CXXRecordDecl* rd = a->getType().getNonReferenceType()->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->isLambda()) return false;
  std::vector<const FunctionDecl*> ops;
  if (const FunctionTemplateDecl* t = rd->getDependentLambdaCallOperator()) {
    for (const FunctionDecl* spec : t->specializations()) ops.push_back(spec);
  } else if (const CXXMethodDecl* op = rd->getLambdaCallOperator()) {
    ops.push_back(op);
  }
  if (ops.empty()) return false;
  for (const FunctionDecl* op : ops) {
    std::vector<QualType> params;
    for (const ParmVarDecl* p : op->parameters()) params.push_back(p->getType());
    if (!readingParams(params)) return false;
  }
  return true;
}

// STN-156: std's comparison function objects (std::less<>,
// std::ranges::less, ...) compare only. Accepted when every instance of the
// call operator compares scalars, so no user operator runs: std::less<>
// forwards its arguments (`int&`) to a built-in comparison.
bool Checker::stdComparisonObject(const CXXRecordDecl* rd, const std::vector<const FunctionDecl*>& ops) {
  static const std::set<std::string> names = {
      "std::less",        "std::greater",        "std::less_equal",        "std::greater_equal",
      "std::equal_to",    "std::not_equal_to",   "std::ranges::less",      "std::ranges::greater",
      "std::ranges::less_equal", "std::ranges::greater_equal", "std::ranges::equal_to",
      "std::ranges::not_equal_to", "std::compare_three_way"};
  if (pork::library::projectDeclaration(*rd) ||
      !names.contains(rd->getQualifiedNameAsString()))
    return false;
  for (const FunctionDecl* op : ops)
    for (const ParmVarDecl* p : op->parameters())
      if (!p->getType().getNonReferenceType()->isScalarType()) return false;
  return true;
}

// STN-156: a code-running argument that cannot write what the std
// function gives it: a lambda as above, a function (pointer or reference)
// or a function object class of the program whose call operators (as name
// lookup finds them, every instance of a template) take each
// parameter by value or const&, or one of std's comparison objects over
// scalars. Bodies are checked as callees, as before.
bool Checker::readingCallable(const Expr* a) const {
  if (readingLambda(a)) return true;
  if (notFnFunction(a->IgnoreImplicit()) != nullptr) return true;  // STN-262: reads as f does
  QualType t = a->getType().getNonReferenceType();
  if (t->isFunctionPointerType() || t->isFunctionType()) {
    const auto* fp = (t->isFunctionType() ? t : t->getPointeeType())->getAs<FunctionProtoType>();
    if (fp == nullptr) return false;
    return readingParams(std::vector<QualType>(fp->getParamTypes().begin(), fp->getParamTypes().end()));
  }
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || rd->isLambda() || !rd->hasDefinition()) return false;
  std::vector<const FunctionDecl*> ops;
  callOperators(rd, ops);
  if (ops.empty()) return false;
  if (stdComparisonObject(rd, ops)) return true;
  if (pork::library::systemDeclaration(*rd)) return false;
  for (const FunctionDecl* op : ops) {
    std::vector<QualType> params;
    for (const ParmVarDecl* p : op->parameters()) params.push_back(p->getType());
    if (!readingParams(params)) return false;
  }
  return true;
}

// STN-153: en std-funktion som enligt std.txt bara läser (reads, access) och
// inte får något argument som kan köra kod (std::find, std::ranges::find),
// utom en lambda, funktion eller ett funktionsobjekt som bara får läsa
// (STN-156).
bool Checker::readingStdCall(const CallExpr& call, const FunctionDecl& f) const {
  if (!inSystemHeader(f) || !types_.libraryReads(f)) return false;
  unsigned first = objectBeforeParameters(call, f) ? 1 : 0;
  for (unsigned i = first; i < call.getNumArgs(); ++i)  // ett standardargument är std:s eget (std::identity)
    if (!isa<CXXDefaultArgExpr>(call.getArg(i)->IgnoreImplicit()) && callable(call.getArg(i)) &&
        !readingCallable(call.getArg(i)))
      return false;
  return true;
}

// STN-153: resultatet av en läsande std-funktion som fått en const vy (eller
// en iterator ur en): en skrivbar vy ska användas som en, annat är läst.
bool Checker::readingResultOk(const CallExpr& call) {
  return !types_.writableView(call.getType()) || readOnlyViewUse(&call);
}

// STN-123: en skrivbar vy (värde) ur ett const-objekt används bara läsande:
// bunden till en const lokal, jämförd, konverterad till en typ som inte är
// en skrivbar vy (span<const T>), objekt för en const-metod som inte ger
// skrivåtkomst, eller argument till en egen funktion som tar den som const.
bool Checker::readOnlyViewUse(const Expr* e) {
  auto& ctx = const_cast<ASTContext&>(types_.context());
  const Stmt* cur = e;
  for (;;) {
    auto parents = ctx.getParents(*cur);
    if (parents.size() != 1) return false;
    if (const auto* vd = parents[0].get<VarDecl>()) {
      QualType t = vd->getType();
      return t->isReferenceType() ? t->getPointeeType().isConstQualified()
                                  : t.isConstQualified() || becomesReadView(*vd);
    }
    const Stmt* up = parents[0].get<Stmt>();
    if (up == nullptr) return false;
    if (const auto* ic = dyn_cast<ImplicitCastExpr>(up)) {
      if (ic->getCastKind() != CK_NoOp) return false;
      cur = up;
      continue;
    }
    if (isa<ParenExpr, MaterializeTemporaryExpr, ExprWithCleanups, CXXBindTemporaryExpr>(up)) {
      cur = up;
      continue;
    }
    if (const auto* ce = dyn_cast<CXXConstructExpr>(up)) {
      if (!types_.writableView(ce->getType())) return true;
      if (ce->getNumArgs() != 1) return false;
      cur = up;  // en kopia (som argument by value): dit kopian tar vägen
      continue;
    }
    // STN-153: `it = h.s.begin()` med it en lokal läsvy.
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(up);
        oc != nullptr && oc->getOperator() == OO_Equal && oc->getNumArgs() == 2 && oc->getArg(1) == cur)
      return readView(oc->getArg(0));
    if (const auto* b = dyn_cast<BinaryOperator>(up)) return b->isComparisonOp();
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(up))
      if (oc->isComparisonOp()) return true;
    if (const auto* m = dyn_cast<MemberExpr>(up)) {
      const auto* method = dyn_cast<CXXMethodDecl>(m->getMemberDecl());
      if (method == nullptr || !method->isConst()) return false;
      QualType r = method->getReturnType();
      if (r->isReferenceType() || r->isPointerType())
        return r->getPointeeType().isConstQualified() && !types_.writableView(r->getPointeeType());
      return !types_.writableView(r);
    }
    if (const auto* call = dyn_cast<CallExpr>(up)) {
      const FunctionDecl* f = call->getDirectCallee();
      if (f != nullptr && readingStdCall(*call, *f)) return readingResultOk(*call);  // STN-153
      if (f == nullptr || inSystemHeader(*f) || isa<CXXOperatorCallExpr>(call)) return false;
      for (unsigned i = 0; i < call->getNumArgs() && i < f->getNumParams(); ++i) {
        if (call->getArg(i) != cur) continue;
        QualType p = f->getParamDecl(i)->getType();
        return p->isReferenceType() ? p->getPointeeType().isConstQualified() : p.isConstQualified();
      }
      return false;
    }
    return false;
  }
}

// STN-123: ett pekarfält (till icke-const) läst ur ett const-objekt
// (`b.storage` med `const Box& b`, `r_` i en const-metod) är `T* const`:
// pekaren är const, inte det den pekar på. Den får bara användas läsande.
Reason Checker::constPointerField(const MemberExpr& m) {
  const auto* f = dyn_cast<FieldDecl>(m.getMemberDecl());
  QualType t = m.getType();
  if (f == nullptr || f->getType().isConstQualified() || !t.isConstQualified() || !t->isPointerType()) return std::nullopt;
  QualType pointee = t->getPointeeType();
  if (pointee.isConstQualified() || pointee->isVoidType() || pointee->isFunctionType()) return std::nullopt;
  // A const array accessor has already been restricted to a value read.
  if (arrayLength(*f) || readOnlyPointerUse(&m)) return std::nullopt;
  return "write access through pointer field '" + f->getNameAsString() + "' of a const object (its const is " +
         "shallow; only reads are allowed)";
}

// Används pekarvärdet i fältet e bara läsande? Avrefererat och läst, fält
// via -> lästa, jämfört, testat, konverterat till `const T*`, eller bundet
// till/skickat som `const T*`.
bool Checker::readOnlyPointerUse(const Expr* e) {
  auto& ctx = const_cast<ASTContext&>(types_.context());
  const Stmt* cur = e;
  for (;;) {
    auto parents = ctx.getParents(*cur);
    if (parents.size() != 1) return false;
    if (const auto* vd = parents[0].get<VarDecl>()) return constTarget(vd->getType());
    const Stmt* up = parents[0].get<Stmt>();
    if (up == nullptr) return false;
    if (const auto* c = dyn_cast<ImplicitCastExpr>(up)) {
      switch (c->getCastKind()) {
        case CK_LValueToRValue: case CK_NoOp: case CK_DerivedToBase: case CK_UncheckedDerivedToBase:
          if (constTarget(c->getType())) return true;
          cur = up;
          continue;
        case CK_PointerToBoolean: return true;
        default: return false;
      }
    }
    if (isa<ParenExpr>(up)) {
      cur = up;
      continue;
    }
    if (const auto* u = dyn_cast<UnaryOperator>(up)) return u->getOpcode() == UO_Deref && readOnlyUse(u);
    if (const auto* m = dyn_cast<MemberExpr>(up)) return m->isArrow() && m->getBase() == cur && readOnlyUse(m);
    if (const auto* b = dyn_cast<BinaryOperator>(up))
      // STN-136 checks the common origin. Pointer minus integer still yields a pointer.
      return b->isComparisonOp() || (b->getOpcode() == BO_Sub && b->getType()->isIntegerType());
    // STN-39: en std-konstruktor ur ett intervall läser bara
    // genom iteratorerna (`std::string(buf.data(), r.ptr)`).
    if (const auto* ce = dyn_cast<CXXConstructExpr>(up); ce != nullptr && inSystemHeader(*ce->getConstructor())) {
      for (unsigned i = 0; i < ce->getNumArgs(); ++i)
        if (ce->getArg(i) == cur && types_.libraryIntervalArg(*ce->getConstructor(), i)) return true;
      return false;
    }
    if (const auto* call = dyn_cast<CallExpr>(up)) {
      const FunctionDecl* f = call->getDirectCallee();
      if (f == nullptr) return false;
      // The iterator pair of basic_string::append is a source range.
      const auto* method = dyn_cast<CXXMethodDecl>(f);
      if (method && inSystemHeader(*method) && library::inStdNamespace(*method->getParent()) && hasName(method, "append") &&
          hasName(method->getParent(), "basic_string") && types_.libraryInterval(*method, 0, 1) &&
          call->getNumArgs() == 2 && (call->getArg(0) == cur || call->getArg(1) == cur))
        return true;
      // [iterator.operations], [range.iter.op.distance]: two pointers
      // give a distance by subtraction. A user sentinel could run code.
      if (inSystemHeader(*f)) {
        const unsigned skip = objectBeforeParameters(call, f) ? 1 : 0;
        if (call->getNumArgs() == skip + 2 && call->getArg(skip)->getType()->isPointerType() &&
            call->getArg(skip + 1)->getType()->isPointerType() &&
            (call->getArg(skip) == cur || call->getArg(skip + 1) == cur) &&
            (trustName(*f) == "std::distance" || trustName(*f) == "std::ranges::distance"))
          return true;
      }
      unsigned first = objectBeforeParameters(call, f) ? 1 : 0;
      for (unsigned i = first; i < call->getNumArgs(); ++i)
        if (call->getArg(i) == cur)
          return i - first < f->getNumParams() && constTarget(f->getParamDecl(i - first)->getType());
      return false;
    }
    return false;
  }
}

// STN-123: hamnar kopian e i ett const-objekt? En const lokal (också en
// structured binding), en const&-bindning, en const värdeparameter eller
// en fångst i en lambda som inte är mutable.
bool Checker::constDestination(const Expr* e) {
  auto& ctx = const_cast<ASTContext&>(types_.context());
  const Stmt* cur = e;
  for (;;) {
    auto parents = ctx.getParents(*cur);
    if (parents.size() != 1) return false;
    if (const auto* vd = parents[0].get<VarDecl>()) {
      QualType t = vd->getType();
      return t->isReferenceType() ? t->getPointeeType().isConstQualified()
                                  : t.isConstQualified() || becomesReadView(*vd);
    }
    const Stmt* up = parents[0].get<Stmt>();
    if (up == nullptr) return false;
    if (const auto* ic = dyn_cast<ImplicitCastExpr>(up)) {
      if (ic->getCastKind() != CK_NoOp) return false;
      cur = up;
      continue;
    }
    if (isa<ParenExpr, MaterializeTemporaryExpr, ExprWithCleanups, CXXBindTemporaryExpr, InitListExpr,
            CXXParenListInitExpr>(up)) {
      cur = up;
      continue;
    }
    if (const auto* lambda = dyn_cast<LambdaExpr>(up)) return !mutableLambda(*lambda);
    if (const auto* call = dyn_cast<CallExpr>(up)) {
      const FunctionDecl* f = call->getDirectCallee();
      if (f == nullptr) return false;
      if (readingStdCall(*call, *f)) return readingResultOk(*call);  // STN-153
      unsigned first = objectBeforeParameters(call, f) ? 1 : 0;
      for (unsigned i = first; i < call->getNumArgs(); ++i)
        if (call->getArg(i) == cur)
          return (i - first < f->getNumParams() && f->getParamDecl(i - first)->getType().isConstQualified()) ||
                 positionCopy(*call, *f, i - first);
      return false;
    }
    return false;
  }
}

// STN-123: a copy of a const iterator given as the position of a std
// member function of a container that is not const (`c.erase(it)`,
// `c.insert(it, x)`; `position`, or `range` for every iterator, in
// std.txt). The function uses it only to find the place; what it writes, it
// writes through the container, which already gives write access.
bool Checker::positionCopy(const CallExpr& call, const FunctionDecl& f, unsigned k) const {
  const auto* mc = dyn_cast<CXXMemberCallExpr>(&call);
  const auto* md = dyn_cast<CXXMethodDecl>(&f);
  if (mc == nullptr || md == nullptr || !objectMember(md) || md->isConst() ||
      pork::library::projectDeclaration(f))
    return false;
  const Expr* object = mc->getImplicitObjectArgument();
  if (object == nullptr || object->getType().getNonReferenceType().isConstQualified()) return false;
  auto [position, range] = types_.positionArgs(f);
  return (position && k == 0) || range;
}

// STN-123: en kopia av ett const-objekt av en skrivbar vytyp till något som
// inte är const ger skrivåtkomst till det vyn pekar på. Egna konstruktorer
// granskas i sin kropp (parametern är const där).
Reason Checker::viewCopy(const CXXConstructExpr& ce) {
  const CXXConstructorDecl* ctor = ce.getConstructor();
  if (ctor->isUserProvided() && !inSystemHeader(*ctor)) return std::nullopt;
  if (!types_.writableView(ce.getType())) return std::nullopt;
  for (const Expr* a : ce.arguments())
    if (std::optional<QualType> t = constView(a); t && !constDestination(&ce))
      return "copy of a const " + types_.typeName(*t) +
             " gives write access (its const is shallow; only reads are allowed)";
  return std::nullopt;
}

// STN-123: ett const-objekt av en skrivbar vytyp som referensargument till
// std eller en implicit medlemsfunktion (kopieringstilldelning), som kan
// kopiera det eller skriva genom det. Jämförelser läser.
Reason Checker::viewArgument(const CallParts& c) {
  const FunctionDecl& f = *c.callee;
  const auto* md = dyn_cast<CXXMethodDecl>(&f);
  bool implicit = md != nullptr && !md->isUserProvided();
  // STN-153: en lokal läsvy som icke-const referens till egen kod, som kan skriva genom den.
  for (unsigned i = 0; i < c.args.size() && i < f.getNumParams(); ++i) {
    QualType p = f.getParamDecl(i)->getType();
    if (p->isReferenceType() && !p->getPointeeType().isConstQualified() && readView(c.args[i]))
      return "passes a view read through a const object to '" + displayName(f) +
             "' by non-const reference (only reads are allowed)";
  }
  if (!inSystemHeader(f) && !implicit) return std::nullopt;
  switch (f.getOverloadedOperator()) {
    case OO_EqualEqual: case OO_ExclaimEqual: case OO_Less: case OO_Greater: case OO_LessEqual:
    case OO_GreaterEqual: case OO_Spaceship:
      return std::nullopt;
    default:
      break;
  }
  // `r - c.begin()` with r const: the distance reads both, as a comparison.
  if (iteratorDifference(f)) return std::nullopt;
  if (isa<CXXConstructorDecl>(f)) return std::nullopt;  // viewCopy
  // STN-153: `it = x` med it en lokal läsvy håller fortfarande bara läsning.
  if (f.getOverloadedOperator() == OO_Equal && c.object != nullptr && readView(c.object)) return std::nullopt;
  // STN-153: en std-funktion som bara läser; resultatet följs.
  if (const auto* call = dyn_cast_or_null<CallExpr>(c.call); call != nullptr && readingStdCall(*call, f)) {
    std::optional<QualType> t;
    for (const Expr* a : c.args)
      if (!t) t = constView(a);
    if (!t) return std::nullopt;
    if (readingResultOk(*call)) return std::nullopt;
    return "writable view through a const " + types_.typeName(*t) + " (its const is shallow; only reads are allowed)";
  }
  for (unsigned i = 0; i < c.args.size(); ++i) {
    if (i < f.getNumParams() && !f.getParamDecl(i)->getType()->isReferenceType()) continue;  // kopia: viewCopy
    if (std::optional<QualType> t = constView(c.args[i]))
      return "passes a const " + types_.typeName(*t) + " to '" + (niebloidName(f).empty() ? displayName(f) : niebloidName(f)) +
             "', which may copy it or write through it (its const is shallow; only reads are allowed)";
  }
  return std::nullopt;
}

bool Checker::constTarget(QualType t) {
  return (t->isReferenceType() || t->isPointerType()) && t->getPointeeType().isConstQualified();
}

// Används värdet av e (en T& eller T*) bara för att läsa?
bool Checker::readOnlyUse(const Expr* e) const {
  auto& ctx = const_cast<ASTContext&>(types_.context());
  const Stmt* cur = e;
  for (;;) {
    auto found = ctx.getParents(*cur);
    std::vector<DynTypedNode> parents(found.begin(), found.end());
    // Ett element i en klammerlista har två föräldrar: den syntaktiska
    // listan och den semantiska konverteringen (`Ref{x.get(), 0}`, där
    // int* blir const int*). Den semantiska säger hur värdet används.
    if (parents.size() == 2) {
      auto semantic = [&](const DynTypedNode& list, const DynTypedNode& cast) {
        const auto* ic = cast.get<ImplicitCastExpr>();
        return list.get<InitListExpr>() != nullptr && ic != nullptr && ic->getSubExpr() == cur;
      };
      if (semantic(parents[0], parents[1])) parents = {parents[1]};
      else if (semantic(parents[1], parents[0])) parents = {parents[0]};
    }
    if (parents.size() != 1) return false;
    if (const auto* vd = parents[0].get<VarDecl>()) return constTarget(vd->getType());
    const Stmt* up = parents[0].get<Stmt>();
    if (up == nullptr) return false;
    if (const auto* c = dyn_cast<ImplicitCastExpr>(up)) {
      switch (c->getCastKind()) {
        case CK_LValueToRValue: case CK_PointerToBoolean: return true;
        case CK_NoOp:
          if (constTarget(c->getType()) || (c->isGLValue() && c->getType().isConstQualified())) return true;
          cur = up;
          continue;
        case CK_DerivedToBase: case CK_UncheckedDerivedToBase:
          cur = up;
          continue;
        default:
          return false;
      }
    }
    if (isa<ParenExpr, ConditionalOperator, MaterializeTemporaryExpr, ExprWithCleanups>(up)) {
      cur = up;
      continue;
    }
    if (const auto* m = dyn_cast<MemberExpr>(up)) {
      if (isa<FieldDecl>(m->getMemberDecl())) {
        cur = up;
        continue;
      }
      const auto* method = dyn_cast<CXXMethodDecl>(m->getMemberDecl());
      return method != nullptr && method->isConst();
    }
    if (const auto* u = dyn_cast<UnaryOperator>(up)) {
      if (u->getOpcode() != UO_Deref && u->getOpcode() != UO_AddrOf) return false;
      cur = up;
      continue;
    }
    if (const auto* b = dyn_cast<BinaryOperator>(up)) return b->isComparisonOp();
    // Stone returnerar bara värden, const T& och const T* (STN-9/10/11).
    if (isa<ReturnStmt>(up)) return true;
    if (const auto* ce = dyn_cast<CXXConstructExpr>(up))  // kopia: T(const T&)
      return ce->getConstructor()->isCopyOrMoveConstructor() && ce->getNumArgs() == 1 &&
             ce->getConstructor()->getParamDecl(0)->getType()->getPointeeType().isConstQualified();
    if (const auto* call = dyn_cast<CallExpr>(up)) {
      const FunctionDecl* f = call->getDirectCallee();
      if (f == nullptr) return false;
      unsigned first = 0;
      if (const auto* md = dyn_cast<CXXMethodDecl>(f); md != nullptr && objectMember(md) && isa<CXXOperatorCallExpr>(call)) {
        if (call->getArg(0) == cur) return md->isConst();
        first = 1;
      }
      for (unsigned i = first; i < call->getNumArgs(); ++i) {
        if (call->getArg(i) != cur) continue;
        if (i - first >= f->getNumParams()) return false;
        QualType p = f->getParamDecl(i - first)->getType();
        if (!p->isReferenceType() || p->getPointeeType().isConstQualified()) return true;
        // STN-70, STN-25: make_unique<T>(x) binds a forwarding reference
        // even for a scalar copy. A read-only parameter alone is not enough:
        // other calls can return or store a reference to x.
        QualType source = p->getPointeeType();
        if (!source->isArithmeticType() || f->getNumParams() != 1 ||
            f->getQualifiedNameAsString() != "std::make_unique" || !isUniquePtrType(f->getReturnType()))
          return false;
        QualType element = sharedElement(f->getReturnType());
        if (element.isNull() || (!ctx.hasSameUnqualifiedType(source, element) && !integerRangeFits(ctx, source, element)))
          return false;
        return paramMode(*f, 0) == Mode::constRef;
      }
      return false;
    }
    return false;
  }
}

// STN-263: the algorithms of [specialized.algorithms] begin and end the
// lifetime of objects in raw storage. Trusting them would need a model of
// which elements are made, live and destroyed ([basic.life]): a read after
// std::destroy, or a destroy twice, is undefined and no sanitizer sees it.
// They are rejected with this reason, also when a trust file names them,
// and the reason steers to a container.
Reason Checker::rawStorageAlgorithm(const FunctionDecl& callee) {
  if (!inSystemHeader(callee)) return std::nullopt;
  std::string shown = niebloidName(callee);  // std::ranges::destroy
  std::string name;
  if (shown.starts_with("std::ranges::")) {
    name = shown.substr(std::string_view("std::ranges::").size());
  } else {
    if (isa<CXXMethodDecl>(callee) || !pork::library::inStdNamespace(callee) || callee.getIdentifier() == nullptr)
      return std::nullopt;
    name = callee.getName().str();
    shown = "std::" + name;
  }
  static const std::set<std::string, std::less<>> family = {
      "uninitialized_copy",    "uninitialized_copy_n",
      "uninitialized_move",    "uninitialized_move_n",
      "uninitialized_fill",    "uninitialized_fill_n",
      "uninitialized_default_construct", "uninitialized_default_construct_n",
      "uninitialized_value_construct",   "uninitialized_value_construct_n",
      "destroy",               "destroy_n",
      "destroy_at",            "construct_at"};
  if (!family.contains(name)) return std::nullopt;
  return "calls " + shown +
         ", a raw-storage algorithm ([specialized.algorithms]) that begins or ends the lifetime of objects, which "
         "Stone does not follow: make and destroy the objects through a container (std::vector, std::optional) "
         "(STN-263)";
}

// STN-118: make_unique_for_overwrite/make_shared_for_overwrite
// standardinitierar (`new T`, [unique.ptr.create]): en skalär eller ett fält
// utan initierare får ett obestämt värde.
Reason Checker::forOverwrite(const FunctionDecl& callee) {
  std::string name = callee.getQualifiedNameAsString();
  if (name != "std::make_unique_for_overwrite" && name != "std::make_shared_for_overwrite") return std::nullopt;
  const TemplateArgumentList* targs = callee.getTemplateSpecializationArgs();
  if (targs == nullptr || targs->size() == 0 || targs->get(0).getKind() != TemplateArgument::Type)
    return name + " of an unknown type";
  QualType t = targs->get(0).getAsType().getCanonicalType();
  if (const ArrayType* a = t->getAsArrayTypeUnsafe()) t = a->getElementType().getCanonicalType();
  std::string why = name + " leaves " + types_.typeName(t);
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return why + " indeterminate";
  rd = rd->getDefinition();
  if (rd->hasTrivialDefaultConstructor()) {
    if (!hasFields(t)) return std::nullopt;
    return why + " indeterminate (trivial default constructor)";
  }
  // En egen standardkonstruktor granskas där den skrivs (STN-66); en implicit
  // ska ge varje fält ett värde.
  for (const CXXConstructorDecl* ctor : rd->ctors())
    if (ctor->isDefaultConstructor() && ctor->isUserProvided()) return std::nullopt;
  if (auto r = defaultInit(*rd)) return why + " partly indeterminate: " + *r;
  return std::nullopt;
}

// STN-170: std::format, std::print och std::println är betrodda (std.trust),
// och fmt::format, fmt::print och fmt::println när trust-filen nämner dem,
// men bara för argument som std formaterar utan användarens kod: en egen
// std::formatter kan göra vad som helst, och en pekare (`const char*`)
// måste peka på en avslutad sträng ([format.formatter.spec]).
bool Checker::formatOutput(const FunctionDecl& fd) {
  if (!inSystemHeader(fd)) return false;
  std::string n = trustName(fd);
  return n == "std::format" || n == "std::print" || n == "std::println" || n == "fmt::format" ||
         n == "fmt::print" || n == "fmt::println";
}

// std::print, std::println, fmt::print och fmt::println: skriver ut.
bool Checker::printsOutput(const FunctionDecl& fd) {
  if (!formatOutput(fd)) return false;
  std::string n = trustName(fd);
  return n != "std::format" && n != "fmt::format";
}

// Ett formaterat argument som std::formatter för char klarar själv.
bool Checker::formattable(const Expr* arg) {
  if (literalChoice(arg)) return true;
  QualType t = arg->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType();
  if (t->isBooleanType() || t->isIntegerType()) return !t->isEnumeralType();
  if (t->isRealFloatingType()) return true;
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getTemplateArgs().size() == 0) return false;
  std::string name = spec->getSpecializedTemplate()->getQualifiedNameAsString();
  if (name != "std::basic_string" && name != "std::basic_string_view") return false;
  const TemplateArgument& ch = spec->getTemplateArgs()[0];
  return ch.getKind() == TemplateArgument::Type && isPlainChar(ch.getAsType());
}

Reason Checker::formatArguments(const CallParts& c) {
  if (!formatOutput(*c.callee)) return std::nullopt;
  std::string name = trustName(*c.callee);
  unsigned i = 0;
  if (i < c.args.size() && c.args[i]->getType()->isPointerType()) {
    if (!standardFile(c.args[i]))
      return "'" + name + "' to a FILE* other than stdout and stderr (STN-170)";
    ++i;
  } else if (i < c.args.size() && isOutputStreamRef(c.callee->getParamDecl(0)->getType())) {
    // std::print(os, ...) och std::println(os, ...) ([ostream.formatted.print])
    // till std::cout, std::cerr, std::clog eller en std::ostream&-parameter,
    // som för `<<` (STN-170); strömmen redovisas som `output std::cout`.
    std::string stream = standardStream(c.args[i]);
    if (stream.empty()) stream = streamParameter(c.args[i]);
    if (stream.empty())
      return "'" + name + "' to a stream other than std::cout, std::cerr, std::clog or a std::ostream& parameter (STN-170)";
    callees_.emplace("output:" + stream, Callee{stream, "output " + stream, true, ""});
    ++i;
  }
  if (i >= c.args.size() || !formatStringFromLiteral(withoutConversions(c.args[i])))
    return "'" + name + "' without a literal format string (STN-170)";
  ++i;
  for (; i < c.args.size(); ++i) {
    if (!formattable(c.args[i]))
      return "argument " + std::to_string(i + 1) + " of '" + name + "' has type " +
             c.args[i]->getType().getNonReferenceType().getAsString() +
             " (STN-170: only scalars, std::string, std::string_view and literals)";
    if (auto r = choiceConditions(c.args[i])) return r;  // literalArg skips the argument itself
  }
  return std::nullopt;
}

// STN-170: printf and fprintf(stdout|stderr) with an ordinary string
// literal as the format, which clang's format analysis reads: every
// conversion takes one argument whose type matches it exactly (or after
// the default promotions), no %n (it writes), no %p, no `*` and no
// positional arguments, and %s only with a C string of known text
// (cStringSource). puts takes such a C string, putchar a number. Each
// argument is read; the call writes the output and nothing else, so it
// must have the right to a side effect.
Reason Checker::cOutput(const CallParts& c, const std::string& name, bool effectHere) {
  if (!effectHere) return "side effect inside expression: call to '" + name + "' writes output";
  auto readArg = [&](const Expr* a) -> Reason {
    markRead(a);
    return expr(a);
  };
  if (name == "putchar") {
    if (c.args.size() != 1) return "'putchar' with " + std::to_string(c.args.size()) + " arguments";
    if (auto r = readArg(c.args[0])) return r;
  } else if (name == "puts") {
    const Expr* offset = c.args.size() == 1 ? literalSuffixOffset(c.args[0]) : nullptr;
    if (c.args.size() != 1 || (!offset && !cStringSource(c.args[0])))
      return std::string("'puts' of a C string whose text is not known to end (STN-170: a literal or c_str())");
    if (auto r = readArg(offset ? offset : c.args[0])) return r;
  } else {
    unsigned i = 0;
    if (name == "fprintf") {
      if (c.args.empty() || !standardFile(c.args[0]))
        return std::string("'fprintf' to a FILE* other than stdout and stderr (STN-170)");
      i = 1;
    }
    const auto* lit = i < c.args.size() ? dyn_cast<StringLiteral>(c.args[i]->IgnoreParenImpCasts()) : nullptr;
    if (lit == nullptr || !lit->isOrdinary())
      return "'" + name + "' without a literal format string (STN-170)";
    ++i;
    struct Spec {
      analyze_format_string::ArgType type;
      bool string;
    };
    struct Handler : analyze_format_string::FormatStringHandler {
      ASTContext& ctx;
      std::vector<Spec> specs;
      std::string bad;
      explicit Handler(ASTContext& c) : ctx(c) {}
      bool HandleInvalidPrintfConversionSpecifier(const analyze_printf::PrintfSpecifier&, const char*, unsigned) override {
        bad = "an invalid conversion";
        return false;
      }
      void HandleIncompleteSpecifier(const char*, unsigned) override { bad = "an incomplete conversion"; }
      void HandleNullChar(const char*) override { bad = "a null character"; }
      bool HandlePrintfSpecifier(const analyze_printf::PrintfSpecifier& fs, const char*, unsigned,
                                 const TargetInfo&) override {
        using CS = analyze_format_string::ConversionSpecifier;
        CS::Kind k = fs.getConversionSpecifier().getKind();
        if (fs.usesPositionalArg()) bad = "a positional argument";
        else if (fs.getFieldWidth().getHowSpecified() == analyze_format_string::OptionalAmount::Arg ||
                 fs.getPrecision().getHowSpecified() == analyze_format_string::OptionalAmount::Arg)
          bad = "a width or precision from an argument ('*')";
        else if (k == CS::nArg) bad = "%n (it writes through a pointer)";
        else if (k == CS::pArg) bad = "%p";
        if (!bad.empty()) return false;
        if (!fs.consumesDataArgument()) return true;
        specs.push_back({fs.getArgType(ctx, false), k == CS::sArg});
        return true;
      }
    };
    ASTContext& ctx = c.callee->getASTContext();
    Handler h(ctx);
    StringRef text = lit->getString();
    analyze_format_string::ParsePrintfString(h, text.begin(), text.end(), ctx.getLangOpts(), ctx.getTargetInfo(),
                                             false);
    if (!h.bad.empty()) return "'" + name + "' with " + h.bad + " in the format (STN-170)";
    if (h.specs.size() != c.args.size() - i)
      return "'" + name + "' with " + std::to_string(c.args.size() - i) + " arguments for " +
             std::to_string(h.specs.size()) + " conversions (STN-170)";
    for (std::size_t k = 0; k < h.specs.size(); ++k, ++i) {
      const Expr* a = c.args[i];
      if (!h.specs[k].type.isValid()) return "'" + name + "' with a conversion of unknown type (STN-170)";
      auto m = h.specs[k].type.matchesType(ctx, a->getType());
      bool ok = m == analyze_format_string::ArgType::Match || m == analyze_format_string::ArgType::MatchPromotion;
      const Expr* offset = h.specs[k].string ? literalSuffixOffset(a) : nullptr;
      if (h.specs[k].string) ok = ok && (offset || cStringSource(a));
      else ok = ok && !a->getType()->isPointerType() && a->getType()->isScalarType();
      if (!ok)
        return "argument " + std::to_string(i + 1) + " of '" + name + "' has type " + a->getType().getAsString() +
               ", which its conversion does not take (STN-170: matching scalars, %s with a literal or c_str())";
      if (auto r = readArg(offset ? offset : a)) return r;
    }
  }
  callees_.emplace("output:" + name, Callee{name, "output " + name, true, ""});
  return std::nullopt;
}

// STN-170: `std::ostream_iterator<T>(std::cout[, "sep"])`: an output
// iterator that writes each value with << and then the separator. The
// stream is std::cout, std::cerr or std::clog, the separator an ordinary
// literal, and T a type that << writes with the library's own code
// (a number, char, bool, std::string, std::string_view). The copies and
// assignments of the iterator are trusted members (std.trust).
Reason Checker::ostreamIterator(const CallParts& c, const CXXConstructorDecl& ctor) {
  const auto* spec = cast<ClassTemplateSpecializationDecl>(ctor.getParent());
  QualType value = spec->getTemplateArgs()[0].getAsType().getCanonicalType().getUnqualifiedType();
  bool scalar = (value->isIntegerType() && !value->isEnumeralType()) || value->isRealFloatingType() ||
                value->isBooleanType();
  const auto* vs = dyn_cast_or_null<ClassTemplateSpecializationDecl>(value->getAsCXXRecordDecl());
  bool text = vs != nullptr && vs->getTemplateArgs().size() > 0 &&
              (vs->getSpecializedTemplate()->getQualifiedNameAsString() == "std::basic_string" ||
               vs->getSpecializedTemplate()->getQualifiedNameAsString() == "std::basic_string_view") &&
              isPlainChar(vs->getTemplateArgs()[0].getAsType());
  if (!scalar && !text)
    return "std::ostream_iterator of " + value.getAsString() +
           " (STN-170: only numbers, char, bool, std::string and std::string_view)";
  if (c.args.empty()) return std::string("std::ostream_iterator without a stream");
  std::string stream = standardStream(c.args[0]);
  if (stream.empty())
    return std::string("std::ostream_iterator to a stream other than std::cout, std::cerr or std::clog (STN-170)");
  if (c.args.size() > 1 && !literalChoice(c.args[1]))
    return std::string("std::ostream_iterator with a separator that is not a string literal (STN-170)");
  if (c.args.size() > 2) return std::string("std::ostream_iterator with more than two arguments");
  callees_.emplace("output:" + stream, Callee{stream, "output " + stream, true, ""});
  return std::nullopt;
}

// [variant.hash]: the call operator of std::hash<std::variant<Ts...>>,
// which the library may inherit from a helper of its own. It hashes the
// index and, unless the variant is valueless, the active alternative with
// std::hash of that alternative's type. Trusted as std::hash when every Ts
// is a scalar, std::monostate or a std::basic_string with std's traits
// and allocator, whose hash STN-171 trusts; the program's own std::hash of an alternative
// is code the trust does not cover. matched says whether the call is that
// operator at all.
Reason Checker::variantHash(const CallParts& c, bool& matched) {
  matched = false;
  const auto* md = dyn_cast<CXXMethodDecl>(c.callee);
  if (md == nullptr || md->getOverloadedOperator() != OO_Call || c.object == nullptr ||
      !library::systemDeclaration(*md))
    return std::nullopt;
  const CXXRecordDecl* hash = bareType(c.object->IgnoreImpCasts()->getType())->getAsCXXRecordDecl();
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(hash);
  if (spec == nullptr || !systemStdClass(spec, "std::hash") || spec->getTemplateArgs().size() != 1 ||
      spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
    return std::nullopt;
  const auto* variant = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      bareType(spec->getTemplateArgs()[0].getAsType())->getAsCXXRecordDecl());
  if (variant == nullptr || !systemStdClass(variant, "std::variant") || variant->getTemplateArgs().size() != 1 ||
      variant->getTemplateArgs()[0].getKind() != TemplateArgument::Pack)
    return std::nullopt;
  const CXXRecordDecl* owner = md->getParent();
  if (owner != hash && !hash->isDerivedFrom(owner)) return std::nullopt;
  matched = true;
  auto stdString = [](QualType t) {
    const auto* s = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
    if (s == nullptr || !systemStdClass(s, "std::basic_string") || s->getTemplateArgs().size() != 3) return false;
    const auto* traits = s->getTemplateArgs()[1].getAsType()->getAsCXXRecordDecl();
    const auto* alloc = s->getTemplateArgs()[2].getAsType()->getAsCXXRecordDecl();
    return systemStdClass(traits, "std::char_traits") && systemStdClass(alloc, "std::allocator");
  };
  for (const TemplateArgument& a : variant->getTemplateArgs()[0].pack_elements()) {
    QualType t = a.getKind() == TemplateArgument::Type ? bareType(a.getAsType()) : QualType();
    if (t.isNull() ||
        (!t->isScalarType() && !stdString(t) && !systemStdClass(t->getAsCXXRecordDecl(), "std::monostate")))
      return "calls '" + displayName(*md) + "' (std::hash of a std::variant is trusted for alternatives that are "
             "scalars, std::monostate or strings only)";
  }
  Callee called{"std::hash", "std::hash::operator()", true, ""};
  called.group = "std::hash";
  callees_.emplace("variant-hash:" + usrOf(*md), called);
  // An enum is scalar, but the program can specialize its hash.
  return recordUserCode(*md);
}

// STN-199 checks a lambda target as part of the function that builds it.
static const FunctionDecl* lambdaTargetOwner(const LambdaExpr& lambda) {
  ASTContext& ctx = lambda.getLambdaClass()->getASTContext();
  DynTypedNode node = DynTypedNode::create(lambda);
  for (;;) {
    auto parents = ctx.getParents(node);
    if (parents.size() != 1) return nullptr;
    node = parents[0];
    if (const auto* v = node.get<VarDecl>();
        v != nullptr && (v->hasGlobalStorage() || isa<ParmVarDecl>(v)))
      return nullptr;
    if (const auto* f = node.get<FunctionDecl>()) {
      if (const auto* md = dyn_cast<CXXMethodDecl>(f); md != nullptr && md->getParent()->isLambda())
        continue;  // the enclosing function owns checks of nested lambdas
      return f->doesThisDeclarationHaveABody() ? f : nullptr;
    }
  }
}

const Checker::KnownStdFunctionCall* Checker::knownStdFunctionCall(const CallParts& c) {
  const auto* md = dyn_cast<CXXMethodDecl>(c.callee);
  if (!c.dispatch || md == nullptr || c.object == nullptr || !stdFunctionCall(*md)) return nullptr;
  const auto* ref = dyn_cast<DeclRefExpr>(c.object->IgnoreParenImpCasts());
  const auto* var = ref != nullptr ? dyn_cast<VarDecl>(ref->getDecl()) : nullptr;
  if (var == nullptr || ref->refersToEnclosingVariableOrCapture()) return nullptr;
  const ParmVarDecl* param = stdFunctionParameter(*var);
  if (param == nullptr) return nullptr;
  auto [entry, fresh] = stdFunctionTargets_.try_emplace(param);
  if (fresh)
    if (auto targets = stdFunctionParamTargets(*param)) {
      KnownStdFunctionCall known{{}, targets->mayBeEmpty};
      for (const StdFunctionTarget& target : targets->targets) {
        const FunctionDecl* callee = target.fn != nullptr ? target.fn : lambdaTargetOwner(*target.lambda);
        if (callee == nullptr || usrOf(*callee).empty()) return nullptr;
        known.callees.push_back(callee);
      }
      entry->second = std::move(known);
    }
  return entry->second ? &*entry->second : nullptr;
}

Reason Checker::callWith(const CallParts& c, bool effectHere) {
  if (regexObservers_.contains(c.call)) return std::nullopt;
  // STN-222: the iterator a forwarding begin()/end() returns borrows *this;
  // only a range-for uses it (rangeFor checks those calls itself).
  if (TypeRules::forwardingIterator(*c.callee) != nullptr)
    return "calls " + displayName(*c.callee) + ", whose iterator only a range-for over its class may use (STN-222)";
  if (std::string out = cOutputName(*c.callee); !out.empty()) return cOutput(c, out, effectHere);
  if (const auto* ctor = dyn_cast<CXXConstructorDecl>(c.callee); ctor != nullptr && ostreamIteratorCtor(*ctor) &&
                                                                  !ctor->isCopyOrMoveConstructor())
    return ostreamIterator(c, *ctor);
  if (stackReads_.contains(c.call)) return std::nullopt;
  if (auto r = forOverwrite(*c.callee)) return r;
  if (auto r = rawStorageAlgorithm(*c.callee)) return r;
  if (auto r = reversedRange(c)) return r;
  if (auto r = pointerReach(c)) return r;
  if (auto r = formatArguments(c)) return r;
  if (classicObservation(c)) return std::nullopt;
  std::size_t before = handedOver_.size();
  if (auto r = ownershipTransfer(c)) return r;
  if (auto r = sharedAccess(c)) return r;
  // Överlämningen är en del av den nya ägarens sidoeffekt (som en flytt).
  // also into std code that makes the owner (emplace_back).
  if (handedOver_.size() != before && effectHere)
    for (const Expr* a : c.args)
      if (const auto* rc = a != nullptr ? dyn_cast<CXXMemberCallExpr>(a->IgnoreParenImpCasts()) : nullptr;
          rc != nullptr && handedOver_.contains(rc))
        effectGranted_.insert(rc);
  if (auto r = shallowConst(c)) return r;
  if (auto r = viewArgument(c)) return r;  // STN-123
  Reason eraseMismatch;
  if (effectHere)
    if (const CallExpr* algorithm = eraseRemove(c, eraseMismatch)) effectGranted_.insert(algorithm);
  positionReads(c, effectHere);
  const FunctionDecl& callee = *c.callee;
  const KnownStdFunctionCall* knownTargets = knownStdFunctionCall(c);
  // variantHash records the operator itself, under std's public name.
  bool hashOfVariant = false;
  if (auto r = variantHash(c, hashOfVariant)) return r;
  if (const auto* md = dyn_cast<CXXMethodDecl>(&callee);
      !hashOfVariant && md && systemStdClass(md->getParent(), "std::counted_iterator")) {
    if (!countedCalls_.contains(c.call) || !library::systemDeclaration(callee))
      return "std::counted_iterator outside a bounded traversal (STN-35)";
    callees_.emplace(usrOf(callee), Callee{displayName(callee), trustName(callee), true, ""});
  } else if (knownTargets != nullptr) {
    if (knownTargets->mayBeEmpty)
      callees_.emplace("throws:std::bad_function_call",
                       Callee{"std::bad_function_call", "throws std::bad_function_call", true, ""});
    for (const FunctionDecl* target : knownTargets->callees)
      if (auto r = recordCallee(*target)) return r;
  } else if (!hashOfVariant && c.pointer == nullptr) {
    if (auto r = recordCallee(callee, c.dispatch)) return r;
  }
  if (auto r = moveOrder(c)) return r;
  std::vector<Use> captured;
  if (auto r = lambdaArguments(c, captured)) return r;
  // STN-204: a std algorithm called with an execution policy other than
  // std::execution::seq may run its element access functions in several
  // threads at once or interleave them in one ([algorithms.parallel.exec]).
  // Only the algorithms STN-204 checks for that are allowed; under seq
  // the calls run in the calling thread one at a time, as without a policy.
  if (callee.getNumParams() > 0 && executionPolicy(callee.getParamDecl(0)->getType()) &&
      !sequencedPolicy(callee.getParamDecl(0)->getType())) {
    std::string n = trustName(callee);
    static const std::set<std::string, std::less<>> parallel = {"std::for_each", "std::for_each_n", "std::transform",
                                                                "std::count_if", "std::fill",     "std::count",
                                                                "std::reduce"};
    if (n.starts_with("std::") && !parallel.contains(n) && !parallelOrdering(n))
      return "calls " + n +
             " with an execution policy other than std::execution::seq, which may run its calls in several "
             "threads at once or interleave them (STN-204)";
  }
  // STN-204: std::fill and std::count with an execution policy reach the
  // elements from several threads at once: objects of their own, as for
  // the algorithms with a function.
  if (callee.getNumParams() > 0 && executionPolicy(callee.getParamDecl(0)->getType()))
    if (std::string n = trustName(callee); (n == "std::fill" || n == "std::count") && c.args.size() == 4) {
      if (auto r = parallelElements(c, 3)) return r;
      // The comparison or assignment of each element runs in several
      // threads at once too: only a built-in one, which calls no code of
      // the program or std (STN-204 (d) is not checked for it). count:
      // scalar elements and value; fill: a scalar value to scalar elements,
      // or a trivially copyable value of the element type.
      QualType it = c.args[1]->getType().getNonReferenceType().getCanonicalType();
      QualType e;
      if (it->isPointerType()) e = it->getPointeeType();
      else if (const CXXRecordDecl* rd = it->getAsCXXRecordDecl(); rd != nullptr && rd->hasDefinition())
        for (const CXXMethodDecl* m : rd->getDefinition()->methods())
          if (m->getOverloadedOperator() == OO_Star && m->getNumParams() == 0) e = m->getReturnType().getNonReferenceType();
      QualType v = c.args[3]->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType();
      e = e.isNull() ? e : e.getCanonicalType().getUnqualifiedType();
      bool builtin = !e.isNull() && ((e->isScalarType() && v->isScalarType()) ||
                                     (n == "std::fill" && e == v && e.isTriviallyCopyableType(callee.getASTContext())));
      if (!builtin)
        return "calls " + n + " with an execution policy over elements of type " +
               (e.isNull() ? std::string("unknown") : types_.typeName(e)) + " and a value of type " +
               types_.typeName(v) + ": only a built-in " + (n == "std::fill" ? "assignment" : "comparison") +
               " runs in several threads at once (STN-204)";
    }
  // STN-204: an ordering algorithm with an execution policy (not seq) and no
  // comparison argument compares the elements with their operator< in
  // several threads at once: objects of their own, and a built-in <, which
  // calls no code (an operator< of the program is not checked for (d)).
  if (callee.getNumParams() > 0 && executionPolicy(callee.getParamDecl(0)->getType()) &&
      !sequencedPolicy(callee.getParamDecl(0)->getType()) && parallelOrdering(trustName(callee)) &&
      std::ranges::none_of(c.args, [](const Expr* a) { return callable(a); })) {
    std::string n = trustName(callee);
    if (auto r = parallelElements(c)) return r;
    QualType it = c.args.size() > 1 ? c.args[1]->getType().getNonReferenceType().getCanonicalType() : QualType();
    QualType e;
    if (!it.isNull() && it->isPointerType()) e = it->getPointeeType();
    else if (const CXXRecordDecl* rd = it.isNull() ? nullptr : it->getAsCXXRecordDecl(); rd != nullptr && rd->hasDefinition())
      for (const CXXMethodDecl* m : rd->getDefinition()->methods())
        if (m->getOverloadedOperator() == OO_Star && m->getNumParams() == 0) e = m->getReturnType().getNonReferenceType();
    if (e.isNull() || !e->isScalarType())
      return "calls " + n + " with an execution policy and no comparison over elements of type " +
             (e.isNull() ? std::string("unknown") : types_.typeName(e.getUnqualifiedType())) +
             ": only a built-in < runs in several threads at once; give a lambda (STN-204)";
  }
  // STN-204: std::reduce with an execution policy adds the elements in
  // several threads at once: objects of their own, and a built-in +
  // (std::plus over scalars), which calls no code.
  if (callee.getNumParams() > 0 && executionPolicy(callee.getParamDecl(0)->getType()) &&
      trustName(callee) == "std::reduce") {
    if (auto r = parallelElements(c, 3)) return r;
    QualType it = c.args.size() > 1 ? c.args[1]->getType().getNonReferenceType().getCanonicalType() : QualType();
    QualType e;
    if (!it.isNull() && it->isPointerType()) e = it->getPointeeType();
    else if (const CXXRecordDecl* rd = it.isNull() ? nullptr : it->getAsCXXRecordDecl(); rd != nullptr && rd->hasDefinition())
      for (const CXXMethodDecl* m : rd->getDefinition()->methods())
        if (m->getOverloadedOperator() == OO_Star && m->getNumParams() == 0) e = m->getReturnType().getNonReferenceType();
    bool builtin = !e.isNull() && e->isScalarType() &&
                   (c.args.size() < 4 || c.args[3]->getType().getNonReferenceType()->isScalarType());
    if (builtin && c.args.size() == 5) {
      const CXXRecordDecl* op = c.args[4]->getType().getNonReferenceType()->getAsCXXRecordDecl();
      builtin = op != nullptr && TypeRules::inSystemHeader(*op) && op->getQualifiedNameAsString() == "std::plus";
    }
    if (!builtin)
      return "calls std::reduce with an execution policy and an operation other than std::plus over scalars: only "
             "a built-in + runs in several threads at once (STN-204)";
  }
  std::vector<Use> uses = usesOf(c);
  // std::cout, std::cerr and std::clog handed to a std::ostream&
  // parameter of the program's own are no place in the program's data
  // (callArgument recorded the output); two of them may be the same stream.
  if (!inSystemHeader(*c.callee))
    std::erase_if(uses, [](const Use& u) { return u.e != nullptr && !standardStream(u.e).empty(); });
  for (const Use& u : uses) {
    if (u.mode == Mode::mutRef) markWrite(u.e);
    else markRead(u.e);
  }
  // STN-224, [refwrap.helpers]: std::ref(x) only stores the address of x;
  // what is written through the wrapper later is the loan model's. It counts
  // as a write of x above (the function may change x), but it is no side
  // effect inside the expression: `{std::ref(x), std::ref(y)}`.
  // As an argument of a std::async call or a std::jthread it stays one: the
  // task writes x from there on, and another task may run beside it
  // (STN-208).
  if (inSystemHeader(*c.callee) && c.callee->getQualifiedNameAsString() == "std::ref" && !taskArgument(c.call))
    for (Use& u : uses)
      if (u.mode == Mode::mutRef) u.mode = Mode::constRef;
  uses.insert(uses.end(), captured.begin(), captured.end());  // u.e == nullptr, bara vägen
  // STN-133: m[k].push_back(x) som hel sats: insättningen sker före
  // anropet ([expr.call]/8, objektet före argumenten) och ändrar samma m.
  if (effectHere && c.object != nullptr && !c.arrow)
    if (const CallExpr* ins = insertingRoot(c.object)) effectGranted_.insert(ins);
  // STN-145: c.add(1).add(2): objektet är resultatet av ett anrop som
  // returnerar *this (STN-73, en väg till samma objekt). Det körs före det
  // yttre anropets argument och kropp ([expr.call]/8): ändringarna av
  // objektet sker en i taget i bestämd ordning, som i separata satser.
  if (effectHere && c.object != nullptr && !c.arrow)
    if (const auto* inner = dyn_cast<CallExpr>(stripNoOp(c.object)))
      if (const FunctionDecl* f = inner->getDirectCallee(); f != nullptr && returnsThisChecked(*f))
        effectGranted_.insert(inner);
  // STN-208, STN-209: get() or wait() right on a std::async call: the call
  // runs before them, and they change only the temporary future.
  if (effectHere && c.call != nullptr)
    if (const CallExpr* async = asyncWaitedOn(c.call)) effectGranted_.insert(async);
  // STN-21: trim(s) as ltrim(rtrim(s)), inc(first(v)): an argument bound to
  // a writable reference parameter is a call that is a path (STN-10, STN-73,
  // STN-76) to what it changes. It runs to its end before the outer call's
  // body starts ([expr.call]/8), so the changes happen one at a time in a
  // fixed order, as in separate statements. Only the order against the
  // other arguments is not fixed: they shall not reach anything the inner
  // call names (literals, constants, default arguments, and local numbers
  // that the inner call does not name and nothing borrows).
  // STN-145: likewise a call whose result is given as a value (a by-value
  // or const T& parameter of a free function or constructor):
  // `std::mt19937 gen(rd());`, `f(next(g))`. It runs to its end before the
  // outer call starts; the outer call reads only its result.
  if (effectHere)
    for (unsigned i = 0; i < c.args.size() && i < callee.getNumParams(); ++i) {
      QualType pt = callee.getParamDecl(i)->getType();
      const bool byValue = !pt->isReferenceType() ||
                           (pt->isLValueReferenceType() && pt.getNonReferenceType().isConstQualified());
      if (!byValue && (!pt->isLValueReferenceType() || pt.getNonReferenceType().isConstQualified())) continue;
      const auto* inner = dyn_cast<CallExpr>(byValue ? valueCall(c.args[i]) : stripNoOp(c.args[i]));
      const FunctionDecl* f = inner != nullptr ? inner->getDirectCallee() : nullptr;
      if (f == nullptr) continue;
      if (!byValue && !(!returnsParamsRefChecked(*f).empty() || returnsMemberRefChecked(*f) ||
                        (isa<CXXMemberCallExpr>(inner) && returnsThisChecked(*f))))
        continue;
      std::set<const VarDecl*> named;
      std::function<void(const Stmt*)> names = [&](const Stmt* s) {
        if (s == nullptr) return;
        if (const auto* d = dyn_cast<DeclRefExpr>(s))
          if (const auto* v = dyn_cast<VarDecl>(d->getDecl())) named.insert(v);
        for (const Stmt* k : s->children()) names(k);
      };
      names(inner);
      bool others = c.object == nullptr;
      for (unsigned j = 0; others && j < c.args.size(); ++j) {
        if (j == i) continue;
        // A variable bound to a reference parameter is not read when the
        // argument is evaluated: its place is the same in every order
        // (aliasing between the parameters is the loan model's, G3).
        if (j < callee.getNumParams() && callee.getParamDecl(j)->getType()->isReferenceType())
          if (const auto* d = dyn_cast<DeclRefExpr>(stripNoOp(c.args[j])); d != nullptr && isa<VarDecl>(d->getDecl()))
            continue;
        others = inertArgument(c.args[j], named);
      }
      if (others) effectGranted_.insert(inner);
    }
  if (c.object != nullptr) {
    if (randomDeviceObject(c)) {
      // STN-21: even a draw on a fresh temporary reads external input.
      // checkUses normally ignores changes to temporary receivers.
      if (!effectHere && isa<MaterializeTemporaryExpr>(c.object->IgnoreParens()))
        return "side effect inside expression: call to '" + displayName(callee) +
               "' reads input std::random_device" + oneCallSuffix();
    } else if (auto r = object(c.object, c.arrow)) return r;
  }
  for (unsigned i = 0; i < c.args.size(); ++i)
    if (!literalArg(c, i))
      if (auto r = callArgument(c, i)) {
        if (eraseMismatch && r->starts_with("side effect inside expression: call to '") &&
            (r->ends_with("::begin' modifies its arguments") || r->ends_with("::end' modifies its arguments")))
          return eraseMismatch;
        return r;
      }
  if (auto r = checkUses(uses, effectHere, "'" + displayName(callee) + "'", c.dispatch ? nullptr : &callee)) return r;
  return portEffect(c, uses, effectHere, knownTargets != nullptr);
}

// An argument that reaches nothing a call next to it may change: a
// literal, a constant, a default argument of such, a std temporary built
// from them, or a local number that `named` does not hold and nothing in
// the function borrows (unreachedBy).
// The call an argument given as a value is, through conversions between
// numbers, temporaries and their copies: `gen(rd())` with rd() an unsigned
// int for an unsigned long, `f(make())` for a by-value T.
const Expr* Checker::valueCall(const Expr* e) {
  for (;;) {
    e = e->IgnoreParens();
    if (const auto* ic = dyn_cast<ImplicitCastExpr>(e);
        ic != nullptr && (ic->getCastKind() == CK_NoOp || ic->getCastKind() == CK_LValueToRValue ||
                          ic->getCastKind() == CK_IntegralCast || ic->getCastKind() == CK_IntegralToFloating ||
                          ic->getCastKind() == CK_FloatingCast)) e = ic->getSubExpr();
    // STN-145: the same numeric conversions written explicitly
    // (`static_cast<Seed>(source())`, `Seed(source())`, `(Seed)source()`);
    // never a user-defined conversion, which would be a call of its own.
    else if (const auto* ec = dyn_cast<ExplicitCastExpr>(e);
             ec != nullptr && ec->getType()->isArithmeticType() &&
             ec->getSubExpr()->getType()->isArithmeticType() &&
             (ec->getCastKind() == CK_NoOp || ec->getCastKind() == CK_IntegralCast ||
              ec->getCastKind() == CK_IntegralToFloating || ec->getCastKind() == CK_FloatingCast))
      e = ec->getSubExpr();
    else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
    else if (const auto* k = dyn_cast<CXXConstructExpr>(e); k != nullptr && k->getNumArgs() == 1 &&
                                                            k->getConstructor()->isCopyOrMoveConstructor())
      e = k->getArg(0);
    else return e;
  }
}

bool Checker::inertArgument(const Expr* e, const std::set<const VarDecl*>& named) const {
  for (;;) {
    e = e->IgnoreParenImpCasts();
    if (const auto* d = dyn_cast<CXXDefaultArgExpr>(e)) e = d->getExpr();
    else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
    else if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
    else break;
  }
  if (isa<IntegerLiteral, FloatingLiteral, CharacterLiteral, StringLiteral, CXXBoolLiteralExpr, CXXNullPtrLiteralExpr>(e))
    return true;
  if (const auto* d = dyn_cast<DeclRefExpr>(e)) {
    if (isa<EnumConstantDecl>(d->getDecl())) return true;
    const auto* v = dyn_cast<VarDecl>(d->getDecl());
    return v != nullptr && unreachedBy(*v, named);
  }
  if (const auto* c = dyn_cast<CXXConstructExpr>(e)) {
    const CXXConstructorDecl* k = c->getConstructor();
    if (k == nullptr || pork::library::projectDeclaration(*k)) return false;
    for (const Expr* a : c->arguments())
      if (!inertArgument(a, named)) return false;
    return true;
  }
  return false;
}

// Ett anrop som når en port (dispatch, eller ett argument som är eller
// innehåller en portreferens) kan nå vad som helst utanför funktionen:
// implementationen kan hålla referenser till samma objekt som parametrarna,
// *this eller kontexten (satta i en konstruktor), och anropa tillbaka
// (återinträde). Det är alltid en sidoeffekt, och inget lån in i något
// annat än en lokal variabel får leva över anropet.
// Dispatchande anrop: referensargumenten som inte är lokala, för STN-55
// (implementationerna kan ligga i andra TU:er, Classify avgör).
void Checker::recordDispatch(const CallParts& c, const std::vector<Use>& given) {
  if (dispatchCalls_ == nullptr) return;
  DispatchCall d{usrOf(*c.callee), {}};
  for (const Use& u : withPointerArguments(given)) {
    if (u.e == nullptr || u.e == c.object || u.mode == Mode::value || temporary(u)) continue;
    std::optional<Path> p = pathOfUse(u);
    if (p) {
      const auto* vd = dyn_cast_or_null<VarDecl>(p->root);
      if (vd != nullptr && !(isa<ParmVarDecl>(vd) && vd->getType()->isReferenceType()))
        continue;  // lokal variabel eller värdeparameter (objekttyper är aldrig lokala)
    }
    ArgShape a;
    a.text = p ? p->text : std::string("argument");
    if (!p && u.pointer) a.text = pointerText(u);
    a.type = TypeRules::typeKey(useType(u));
    types_.reachSet(useType(u), a.reach);
    a.isConst = u.mode == Mode::constRef;
    if (p && p->root == nullptr && !p->open && !p->fields.empty()) {
      a.known = true;
      for (const FieldDecl* f : p->fields) {
        if (f->getType()->isReferenceType()) { a.known = false; break; }
        a.containers.insert(TypeRules::typeKey(f->getType()));
      }
    }
    d.args.push_back(std::move(a));
  }
  if (!d.args.empty()) dispatchCalls_->push_back(std::move(d));
}

// a local variable (not a reference) of a polymorphic class that may
// be a value: its dynamic type is its own, and its fields are values, so it
// reaches no port, also converted to a base.
bool Checker::ownPolymorphic(const Expr* e) {
  const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  return vd != nullptr && vd->hasLocalStorage() && !vd->getType()->isReferenceType() &&
         types_.polymorphicValue(vd->getType());
}

// a copy or move of a polymorphic object only from a local variable
// (not a reference) or a temporary of exactly that class; anything else may
// slice (a derived object, or one behind a reference).
Reason Checker::polymorphicCopy(const CXXConstructExpr& ce) {
  const CXXConstructorDecl* ctor = ce.getConstructor();
  const CXXRecordDecl* cls = ctor->getParent();
  if (!ctor->isCopyOrMoveConstructor() || !cls->isPolymorphic() || ce.getNumArgs() < 1) return std::nullopt;
  return polymorphicSource(*cls, ce.getArg(0));
}

// std::unique_ptr<D> converted to std::unique_ptr<B> (also a
// converting assignment): D must be a polymorphic value, so the
// owned object has value fields only and a virtual destructor.
const CXXRecordDecl* Checker::uniquePointee(QualType t) {
  const auto* sp = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (sp == nullptr || sp->getSpecializedTemplate()->getQualifiedNameAsString() != "std::unique_ptr" ||
      sp->getTemplateArgs().size() < 1 || sp->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
    return nullptr;
  return sp->getTemplateArgs()[0].getAsType()->getAsCXXRecordDecl();
}

Reason Checker::ownerConversion(QualType to, const Expr* from) {
  const CXXRecordDecl* b = uniquePointee(to);
  const CXXRecordDecl* d = uniquePointee(from->getType());
  if (b == nullptr || d == nullptr || b->getCanonicalDecl() == d->getCanonicalDecl() || !b->isPolymorphic())
    return std::nullopt;
  if (types_.polymorphicValue(types_.context().getCanonicalTagType(d))) return std::nullopt;
  return "converts std::unique_ptr<" + d->getQualifiedNameAsString() + "> to std::unique_ptr<" +
         b->getQualifiedNameAsString() + ">, and " + d->getQualifiedNameAsString() +
         " is not a polymorphic value (value fields only, a virtual destructor, STN-69)";
}

Reason Checker::polymorphicOwnerConversion(const CXXConstructExpr& ce) {
  if (ce.getNumArgs() < 1) return std::nullopt;
  return ownerConversion(ce.getType(), ce.getArg(0));
}

// The same for an assignment to a local polymorphic value (`s = sq;`).
// Through a reference (`Shape& s`) the assignment writes the Shape part of
// whatever s is, as before.
Reason Checker::polymorphicAssignment(const CXXOperatorCallExpr& oc) {
  const auto* md = dyn_cast_or_null<CXXMethodDecl>(oc.getDirectCallee());
  if (md == nullptr || oc.getNumArgs() != 2 || !md->getParent()->isPolymorphic() ||
      !(md->isCopyAssignmentOperator() || md->isMoveAssignmentOperator()) || !ownPolymorphic(oc.getArg(0)))
    return std::nullopt;
  return polymorphicSource(*md->getParent(), oc.getArg(1));
}

Reason Checker::polymorphicSource(const CXXRecordDecl& klass, const Expr* a) {
  const CXXRecordDecl* cls = &klass;
  for (;;) {
    a = a->IgnoreParens();
    if (const auto* c = dyn_cast<ImplicitCastExpr>(a); c != nullptr && (c->getCastKind() == CK_NoOp || c->getCastKind() == CK_LValueToRValue)) a = c->getSubExpr();
    else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(a)) a = m->getSubExpr();
    else if (const auto* x = dyn_cast<CXXFunctionalCastExpr>(a); x != nullptr && x->getCastKind() == CK_NoOp) a = x->getSubExpr();
    else break;
  }
  const CXXRecordDecl* src = a->getType()->getAsCXXRecordDecl();
  bool same = src != nullptr && src->getCanonicalDecl() == cls->getCanonicalDecl();
  const auto* dr = dyn_cast<DeclRefExpr>(a);
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  bool known = a->isPRValue() || (vd != nullptr && vd->hasLocalStorage() && !vd->getType()->isReferenceType());
  if (same && known) return std::nullopt;
  // STN-216: a final class is no base: an object of its type is of it.
  if (same && cls->hasAttr<FinalAttr>()) return std::nullopt;
  return "copies an object of the polymorphic class " + cls->getQualifiedNameAsString() +
         " from one whose dynamic type may differ (STN-50: the copy may slice it)";
}

Reason Checker::portEffect(const CallParts& c, const std::vector<Use>& uses, bool effectHere,
                           bool knownTargets) {
  if (c.dispatch && !knownTargets) recordDispatch(c, uses);
  // STN-54: an argument whose parameter the callee's visible definition
  // never names gives the callee no way to the implementation behind it.
  auto unnamedInBody = [&c](const Expr* e) {
    const FunctionDecl* def = nullptr;
    if (c.dispatch || c.pointer != nullptr || c.callee == nullptr || e == c.object || !c.callee->hasBody(def) ||
        def == nullptr)
      return false;
    const Expr* bare = e->IgnoreParenImpCasts();
    for (unsigned i = 0; i < c.args.size() && i < def->getNumParams(); ++i)
      if (c.args[i] != nullptr && c.args[i]->IgnoreParenImpCasts() == bare)
        return !def->getParamDecl(i)->isReferenced();
    return false;
  };
  bool reaches = c.dispatch;
  for (const Use& u : uses)
    reaches = reaches || (u.e != nullptr && !temporary(u) && !ownPolymorphic(u.e) &&
                          types_.reachesPort(u.e->getType(), u.e == c.object) && !unnamedInBody(u.e));
  if (!reaches) return std::nullopt;
  std::string callee = c.pointer != nullptr ? "'" + c.pointer->getNameAsString() + "' (a function pointer, STN-203)"
                                             : "'" + displayName(*c.callee) + "'";
  if (!effectHere) return "side effect inside expression: call to " + callee + " reaches a port" + oneCallSuffix();
  return std::nullopt;  // ett lån som porten kan döda: lånemodellen (changeOutside)
}

}  // namespace pork::localcheck
