// STN-186: where the std::unique_ptr<T> of the program get their objects.
#include "LibraryOrigin.hpp"
#include "OwnerOrigins.hpp"
#include "Lookup.hpp"
#include "TypeRules.hpp"

#include <clang/AST/DynamicRecursiveASTVisitor.h>

using namespace clang;

namespace pork {

namespace localcheck {

// STN-186: where the std::unique_ptr<T> of the program get their objects.
namespace {

const ClassTemplateSpecializationDecl* uniquePtrSpec(QualType t) {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  // STN-88: a std::shared_ptr<T> owns its object as well (its last owner
  // deletes it); its origins are T's, shared with std::unique_ptr<T>.
  // STN-197: so does a std::polymorphic<T>, whose object it makes itself.
  if (spec == nullptr ||
      (spec->getQualifiedNameAsString() != "std::unique_ptr" && spec->getQualifiedNameAsString() != "std::shared_ptr" &&
       spec->getQualifiedNameAsString() != "std::polymorphic") ||
      spec->getTemplateArgs().size() == 0 || spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
    return nullptr;
  // a std::unique_ptr<T, Del> with a deleter of its own is another type
  // than std::unique_ptr<T>, and Del, not delete, ends its object.
  if (spec->getQualifiedNameAsString() == "std::unique_ptr" && spec->getTemplateArgs().size() > 1) {
    const TemplateArgument& d = spec->getTemplateArgs()[1];
    const CXXRecordDecl* del = d.getKind() == TemplateArgument::Type ? d.getAsType()->getAsCXXRecordDecl() : nullptr;
    if (del == nullptr || del->getQualifiedNameAsString() != "std::default_delete") return nullptr;
  }
  return spec;
}

QualType uniquePtrElement(const ClassTemplateSpecializationDecl& spec) {
  return spec.getTemplateArgs()[0].getAsType().getCanonicalType().getUnqualifiedType();
}

bool isPolymorphicOwner(const ClassTemplateSpecializationDecl& spec) {
  return spec.getQualifiedNameAsString() == "std::polymorphic";
}

// STN-197: U in `std::in_place_type_t<U>`, or a null type.
QualType inPlaceType(QualType t) {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getQualifiedNameAsString() != "std::in_place_type_t" ||
      spec->getTemplateArgs().size() != 1 || spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
    return {};
  return spec->getTemplateArgs()[0].getAsType().getCanonicalType().getUnqualifiedType();
}

// STN-197: the element types T of the std::polymorphic<T> inside t, through
// the std class templates (what std code may construct one in).
void collectPolymorphicTypes(QualType t, std::vector<QualType>& out, std::set<const CXXRecordDecl*>& seen) {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (spec == nullptr || !seen.insert(spec).second || !library::inStdNamespace(*spec)) return;
  if (spec->getQualifiedNameAsString() == "std::polymorphic" && spec->getTemplateArgs().size() > 0 &&
      spec->getTemplateArgs()[0].getKind() == TemplateArgument::Type) {
    out.push_back(uniquePtrElement(*spec));
    return;
  }
  for (const TemplateArgument& a : spec->getTemplateArgs().asArray()) {
    if (a.getKind() == TemplateArgument::Type) collectPolymorphicTypes(a.getAsType(), out, seen);
    if (a.getKind() == TemplateArgument::Pack)
      for (const TemplateArgument& p : a.pack_elements())
        if (p.getKind() == TemplateArgument::Type) collectPolymorphicTypes(p.getAsType(), out, seen);
  }
}

}  // namespace

std::string ownerTypeName(QualType t, const ASTContext& ctx) {
  PrintingPolicy pp(ctx.getLangOpts());
  pp.SuppressTagKeyword = true;
  return t.getCanonicalType().getUnqualifiedType().getAsString(pp);
}

// Every std::unique_ptr<T> element type inside t: through references,
// pointers, arrays, template arguments, and the fields and bases of classes.
// intoProgram false: only through the std class templates (what std code
// itself may make an owner in), not the fields of the program's classes.
void collectOwnerTypes(QualType t, const ASTContext& ctx, std::set<std::string>& out,
                       std::set<const CXXRecordDecl*>& seen, bool intoProgram) {
  t = t.getNonReferenceType().getCanonicalType();
  while (t->isPointerType() || t->isArrayType())
    t = t->isPointerType() ? t->getPointeeType().getCanonicalType()
                           : QualType(t->getPointeeOrArrayElementType(), 0).getCanonicalType();
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !seen.insert(rd).second) return;
  if (const auto* spec = uniquePtrSpec(t)) {
    QualType e = uniquePtrElement(*spec);
    out.insert(ownerTypeName(e, ctx));
    collectOwnerTypes(e, ctx, out, seen, intoProgram);
    return;
  }
  if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
    for (const TemplateArgument& a : spec->getTemplateArgs().asArray()) {
      if (a.getKind() == TemplateArgument::Type) collectOwnerTypes(a.getAsType(), ctx, out, seen, intoProgram);
      if (a.getKind() == TemplateArgument::Pack)
        for (const TemplateArgument& p : a.pack_elements())
          if (p.getKind() == TemplateArgument::Type) collectOwnerTypes(p.getAsType(), ctx, out, seen, intoProgram);
    }
  if (!rd->hasDefinition()) return;
  rd = rd->getDefinition();
  if (!intoProgram && !ctx.getSourceManager().isInSystemHeader(rd->getLocation())) return;
  for (const FieldDecl* fd : rd->fields()) collectOwnerTypes(fd->getType(), ctx, out, seen, intoProgram);
  for (const CXXBaseSpecifier& b : rd->bases()) collectOwnerTypes(b.getType(), ctx, out, seen, intoProgram);
}

namespace {

// the pointers in an argument of type t that std code may make the
// object of an owner of a type in `owned`: a pointer to T, to a class
// derived from T, or to an element of T[] (for std::unique_ptr<T[]>), the
// argument itself or inside the std class templates (pair, tuple) and the
// aggregates of the program it holds.
void pointeesIn(QualType t, const ASTContext& ctx, const std::set<std::string>& owned, bool direct,
                std::vector<OwnedPointee>& out, std::set<const CXXRecordDecl*>& seen) {
  t = t.getNonReferenceType().getCanonicalType();
  // An array (forwarded by reference, `v.emplace_back(a)`) decays in the std code.
  if (const auto* at = dyn_cast<ArrayType>(t.getTypePtr())) t = ctx.getPointerType(at->getElementType()).getCanonicalType();
  if (t->isPointerType()) {
    QualType u = t->getPointeeType().getCanonicalType().getUnqualifiedType();
    if (u->isFunctionType()) return;
    std::vector<QualType> candidates{u, ctx.getIncompleteArrayType(u, ArraySizeModifier::Normal, 0)};
    if (const CXXRecordDecl* rd = u->getAsCXXRecordDecl(); rd != nullptr && rd->hasDefinition())
      rd->getDefinition()->forallBases([&](const CXXRecordDecl* b) {
        candidates.push_back(ctx.getCanonicalTagType(b));
        return true;
      });
    for (QualType c : candidates)
      if (owned.count(ownerTypeName(c, ctx)) != 0) {
        out.push_back({c, direct});
        return;
      }
    return;
  }
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition() || !seen.insert(rd).second || uniquePtrSpec(t) != nullptr) return;
  rd = rd->getDefinition();
  if (ctx.getSourceManager().isInSystemHeader(rd->getLocation())) {
    // std::pair and std::tuple convert member by member into the owner;
    // iterators and other std types hold pointers std code makes no owner of.
    std::string n = rd->getQualifiedNameAsString();
    if (n != "std::pair" && n != "std::tuple") return;
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
      for (const TemplateArgument& a : spec->getTemplateArgs().asArray()) {
        if (a.getKind() == TemplateArgument::Type) pointeesIn(a.getAsType(), ctx, owned, false, out, seen);
        if (a.getKind() == TemplateArgument::Pack)  // std::tuple<Ts...>
          for (const TemplateArgument& p : a.pack_elements())
            if (p.getKind() == TemplateArgument::Type) pointeesIn(p.getAsType(), ctx, owned, false, out, seen);
      }
    return;
  }
  if (rd->isAggregate())
    for (const FieldDecl* f : rd->fields()) pointeesIn(f->getType(), ctx, owned, false, out, seen);
}

}  // namespace

std::vector<OwnedPointee> ownedPointees(QualType t, const ASTContext& ctx, const std::set<std::string>& owned) {
  std::vector<OwnedPointee> out;
  std::set<const CXXRecordDecl*> seen;
  pointeesIn(t, ctx, owned, true, out, seen);
  return out;
}

namespace {

class OwnerOriginFinder : public DynamicRecursiveASTVisitor {
 public:
  OwnerOriginFinder(const ASTContext& ctx, TypeRules& types, FunctionFacts& f) : ctx_(ctx), types_(types), f_(f) {
    ShouldVisitTemplateInstantiations = true;
    ShouldVisitImplicitCode = true;
  }

  bool VisitCXXConstructExpr(CXXConstructExpr* e) override {
    const auto* owner = uniquePtrSpec(e->getType());
    if (owner != nullptr && isPolymorphicOwner(*owner))
      polymorphicConstruct(*owner, *e);
    else if (const auto* spec = owner)
      for (const Expr* a : e->arguments()) {
        // only the first argument is the object; a deleter given to a
        // std::shared_ptr (program code that ends the object) is an origin
        // outside the owner model.
        if (a != e->getArg(0)) {
          if (spec->getQualifiedNameAsString() == "std::shared_ptr" && !isa<CXXDefaultArgExpr>(a))
            raw(uniquePtrElement(*spec), "gives it a deleter of its own");
          continue;
        }
        check(*spec, a);
      }
    else
      stdCall(e->getConstructor(), e->getType(), {e->getArgs(), e->getNumArgs()});
    // an implicit constructor of the program runs the default member
    // initializers (`std::shared_ptr<T> p{&x};`) where the object is made.
    if (const CXXConstructorDecl* ctor = e->getConstructor();
        ctor != nullptr && ctor->isImplicit() && !ctx_.getSourceManager().isInSystemHeader(ctor->getLocation()) &&
        implicitCtors_.insert(ctor).second)
      for (const CXXCtorInitializer* init : ctor->inits())
        if (init->getInit() != nullptr) TraverseStmt(const_cast<Expr*>(init->getInit()));
    return true;
  }
  // a raw pointer handed to std code that builds a std::unique_ptr<T>
  // or std::shared_ptr<T> inside its own templates (`v.emplace_back(raw)`,
  // `o.emplace(raw)`, `std::pair<std::unique_ptr<T>, int>(raw, 1)`,
  // `m.emplace(k, raw)`): a T* argument of a std call whose object, class,
  // result or template arguments hold an owner of T counts as filling one.
  bool VisitCallExpr(CallExpr* e) override {
    QualType object;
    if (const auto* m = dyn_cast<CXXMemberCallExpr>(e); m != nullptr && m->getImplicitObjectArgument() != nullptr)
      object = m->getImplicitObjectArgument()->getType();
    if (const auto* o = dyn_cast<CXXOperatorCallExpr>(e); o != nullptr && o->getNumArgs() > 0 &&
                                                          isa_and_nonnull<CXXMethodDecl>(o->getDirectCallee()))
      object = o->getArg(0)->getType();
    stdCall(e->getDirectCallee(), object, {e->getArgs(), e->getNumArgs()});
    return true;
  }
  bool VisitCXXMemberCallExpr(CXXMemberCallExpr* e) override {
    const CXXMethodDecl* md = e->getMethodDecl();
    if (md == nullptr || md->getNameAsString() != "reset") return true;
    if (const auto* spec = uniquePtrSpec(ctx_.getCanonicalTagType(md->getParent())))
      for (const Expr* a : e->arguments()) {
        if (a != e->getArg(0)) {  // reset(p, deleter) of a std::shared_ptr
          if (spec->getQualifiedNameAsString() == "std::shared_ptr") raw(uniquePtrElement(*spec), "gives it a deleter of its own");
          continue;
        }
        check(*spec, a);
      }
    return true;
  }
  bool VisitCXXOperatorCallExpr(CXXOperatorCallExpr* e) override {
    if (e->getOperator() != OO_Equal || e->getNumArgs() != 2) return true;
    if (const auto* spec = uniquePtrSpec(e->getArg(0)->getType())) check(*spec, e->getArg(1));
    return true;
  }

 private:
  void stdCall(const FunctionDecl* fd, QualType object, llvm::ArrayRef<const Expr*> args) {
    if (fd == nullptr || !ctx_.getSourceManager().isInSystemHeader(fd->getLocation())) return;
    if (variantConversion(*fd)) return;
    if (!object.isNull() && uniquePtrSpec(object) != nullptr) return;  // reset and the like: VisitCXXMemberCallExpr
    if (const auto* md = dyn_cast<CXXMethodDecl>(fd); md != nullptr && uniquePtrSpec(ctx_.getCanonicalTagType(md->getParent())))
      return;
    std::set<std::string> owned;
    std::set<const CXXRecordDecl*> seen;
    if (!object.isNull()) collectOwnerTypes(object, ctx_, owned, seen, false);
    if (const auto* md = dyn_cast<CXXMethodDecl>(fd)) collectOwnerTypes(ctx_.getCanonicalTagType(md->getParent()), ctx_, owned, seen, false);
    collectOwnerTypes(fd->getReturnType(), ctx_, owned, seen, false);
    if (const TemplateArgumentList* ta = fd->getTemplateSpecializationArgs()) {
      std::vector<QualType> types;
      appendTypeArguments(ta->asArray(), types);  // a pack too
      for (QualType t : types) collectOwnerTypes(t, ctx_, owned, seen, false);
    }
    if (owned.empty()) return;
    // STN-197: a std::polymorphic<T> that std code constructs in place from
    // the arguments (`v.emplace_back(std::in_place_type<D>)`, `o.emplace(D{})`).
    std::vector<QualType> poly;
    std::set<const CXXRecordDecl*> polySeen;
    if (!object.isNull()) collectPolymorphicTypes(object, poly, polySeen);
    if (const auto* md = dyn_cast<CXXMethodDecl>(fd)) collectPolymorphicTypes(ctx_.getCanonicalTagType(md->getParent()), poly, polySeen);
    collectPolymorphicTypes(fd->getReturnType(), poly, polySeen);
    for (QualType to : poly)
      for (const Expr* a : args)
        if (a != nullptr) {
          QualType u = inPlaceType(a->getType());
          if (u.isNull()) u = a->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType();
          madeFrom(to, u);
        }
    // An operator called as a member has its object as the first argument.
    unsigned shift = isa<CXXMethodDecl>(fd) && !isa<CXXConstructorDecl>(fd) && args.size() == fd->getNumParams() + 1 ? 1 : 0;
    for (unsigned i = 0; i < args.size(); ++i) {
      const Expr* a = args[i];
      if (a == nullptr || (i >= shift && keptAsPointer(*fd, i - shift)) || (shift == 1 && i == 0)) continue;
      for (const OwnedPointee& p : ownedPointees(a->getType(), ctx_, owned)) {
        if (p.direct) pointer(p.to, a);
        else raw(p.to, "takes ownership of a raw pointer");
      }
    }
  }

  // STN-197: std::polymorphic<T> makes its object itself: of T without
  // arguments, of U from `std::in_place_type<U>` or from a value of U (after
  // `std::allocator_arg, a`); a copy or a move carries the object.
  void polymorphicConstruct(const ClassTemplateSpecializationDecl& spec, const CXXConstructExpr& e) {
    QualType to = uniquePtrElement(spec);
    std::vector<const Expr*> args;
    for (const Expr* a : e.arguments())
      if (!isa<CXXDefaultArgExpr>(a)) args.push_back(a);
    std::size_t i = 0;
    if (i < args.size())
      if (const CXXRecordDecl* rd = args[i]->getType().getNonReferenceType()->getAsCXXRecordDecl();
          rd != nullptr && rd->getQualifiedNameAsString() == "std::allocator_arg_t")
        i += 2;
    if (i >= args.size()) return;  // T()
    if (uniquePtrSpec(args[i]->getType()) != nullptr) return;  // a copy or a move: same type
    QualType u = inPlaceType(args[i]->getType());
    if (u.isNull()) u = args[i]->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType();
    madeFrom(to, u);
  }

  // an object of class u made for a std::polymorphic<to>, when u is a class
  // derived from to: a polymorphic value (or, for a class that is not
  // polymorphic, a value type) whose copy constructor (and its bases') is not
  // user-provided, since the owner copies it as a u.
  void madeFrom(QualType to, QualType u) {
    const CXXRecordDecl* d = u->getAsCXXRecordDecl();
    const CXXRecordDecl* b = to->getAsCXXRecordDecl();
    if (d == nullptr || b == nullptr || !d->hasDefinition() || !b->hasDefinition() || ctx_.hasSameType(u, to)) return;
    if (!d->getDefinition()->isDerivedFrom(b->getDefinition())) return;
    std::string name = ownerTypeName(u, ctx_);
    if (d->getDefinition()->isPolymorphic() ? !types_.polymorphicValue(u) : !types_.isValueType(u)) {
      raw(to, "makes it own a " + name + ", not a polymorphic value");
      return;
    }
    bool userCopy = false;
    std::vector<const CXXRecordDecl*> todo{d->getDefinition()};
    while (!todo.empty() && !userCopy) {
      const CXXRecordDecl* c = todo.back();
      todo.pop_back();
      for (const CXXConstructorDecl* ctor : c->ctors()) userCopy = userCopy || (ctor->isCopyConstructor() && ctor->isUserProvided());
      for (const CXXBaseSpecifier& s : c->bases())
        if (const CXXRecordDecl* base = s.getType()->getAsCXXRecordDecl(); base != nullptr && base->hasDefinition())
          todo.push_back(base->getDefinition());
    }
    if (userCopy) {
      raw(to, "makes it own a " + name + ", whose copy constructor is user-provided");
      return;
    }
    f_.ownerConversions.emplace(name, ownerTypeName(to, ctx_));
  }

  void raw(QualType to, std::string how) { f_.rawOwners.try_emplace(ownerTypeName(to, ctx_), std::move(how)); }

  void check(const ClassTemplateSpecializationDecl& spec, const Expr* a) {
    if (a == nullptr) return;
    QualType to = uniquePtrElement(spec);
    // a std::unique_ptr<T, Del> with a deleter of its own given to a
    // std::shared_ptr<T>: the shared owner ends the object with Del, and the
    // origins of that owner (kept apart, STN-186) are not followed here.
    if (spec.getQualifiedNameAsString() == "std::shared_ptr")
      if (const auto* from = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
              a->getType().getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
          from != nullptr && from->getQualifiedNameAsString() == "std::unique_ptr" && uniquePtrSpec(a->getType()) == nullptr) {
        raw(to, "takes a std::unique_ptr with a deleter of its own");
        return;
      }
    // From another std::unique_ptr: a conversion carries its origins.
    if (const auto* from = uniquePtrSpec(a->getType())) {
      QualType d = uniquePtrElement(*from);
      if (ctx_.hasSameType(d, to)) return;
      f_.ownerConversions.emplace(ownerTypeName(d, ctx_), ownerTypeName(to, ctx_));
      if (!types_.polymorphicValue(d))
        raw(to, "converts a std::unique_ptr<" + ownerTypeName(d, ctx_) + ">, not a polymorphic value");
      return;
    }
    pointer(to, a);
  }

  // A pointer argument that may become the object of a std::unique_ptr<to>.
  void pointer(QualType to, const Expr* a) {
    if (!a->getType()->isPointerType()) return;
    const Expr* x = a->IgnoreParenImpCasts();
    if (const auto* d = dyn_cast<CXXDefaultArgExpr>(x)) x = d->getExpr()->IgnoreParenImpCasts();
    if (isa<CXXNullPtrLiteralExpr, GNUNullExpr, CXXScalarValueInitExpr, ImplicitValueInitExpr>(x)) return;
    if (a->isNullPointerConstant(const_cast<ASTContext&>(ctx_), Expr::NPC_ValueDependentIsNotNull)) return;
    // STN-90: o.release() of the same type hands the object over.
    if (const auto* rc = dyn_cast<CXXMemberCallExpr>(x);
        rc != nullptr && rc->getMethodDecl() != nullptr && rc->getMethodDecl()->getNameAsString() == "release")
      if (const auto* from = uniquePtrSpec(ctx_.getCanonicalTagType(rc->getMethodDecl()->getParent()));
          from != nullptr && ctx_.hasSameType(uniquePtrElement(*from), to))
        return;
    // new T(...) for unique_ptr<T>, new T[n] for unique_ptr<T[]>, and
    // new D(...) of a polymorphic value D for unique_ptr<B>: what default_delete deletes.
    if (const auto* n = dyn_cast<CXXNewExpr>(x); n != nullptr && n->getNumPlacementArgs() == 0) {
      QualType made = n->getAllocatedType().getCanonicalType().getUnqualifiedType();
      if (n->isArray()) {
        if (to->isIncompleteArrayType() &&
            ctx_.hasSameType(made, QualType(to->getAsArrayTypeUnsafe()->getElementType()).getCanonicalType()))
          return;
        raw(to, "makes it own a new " + ownerTypeName(made, ctx_) + "[]");
        return;
      }
      if (ctx_.hasSameType(made, to)) return;
      if (types_.polymorphicValue(made)) {
        f_.ownerConversions.emplace(ownerTypeName(made, ctx_), ownerTypeName(to, ctx_));
        return;
      }
      raw(to, "makes it own a new " + ownerTypeName(made, ctx_) + ", not a polymorphic value");
      return;
    }
    raw(to, "takes ownership of a raw pointer");
  }

  const ASTContext& ctx_;
  TypeRules& types_;
  FunctionFacts& f_;
  std::set<const CXXConstructorDecl*> implicitCtors_;
};

// a call that gets an object of the caller's and is judged on its own:
// a user-provided, non-virtual function of the program. What it does with the
// object is in its own ownerTypes, and a caller of a function that is not
// Stone is not Stone. Anything else (std code, implicit or defaulted members,
// virtual dispatch, calls through pointers) counts as touching the whole object.
bool judgedOnItsOwn(const FunctionDecl* callee, const ASTContext& ctx) {
  if (callee == nullptr || callee->isDefaulted() || !callee->isUserProvided()) return false;
  // A body that is not analysed here (none in the unit, or pork::trusted) has
  // no owner types of its own.
  if (!callee->hasBody() || hasAnnotation(*callee, Annotation::trusted)) return false;
  if (const auto* md = dyn_cast<CXXMethodDecl>(callee); md != nullptr && (md->isVirtual() || md->getParent()->isLambda()))
    return false;
  return !ctx.getSourceManager().isInSystemHeader(callee->getLocation());
}

// STN-186: the owners a function receives are those reachable from what
// it touches of its parameters and of *this, not from every type they reach.
// Each use of a parameter or of `this` is followed up through field accesses
// (`r.a.b`, `this->a`, `p->a`); the type reached there is touched, unless the
// value is only the object or an argument of a call judged on its own.
class TouchedOwners : public DynamicRecursiveASTVisitor {
 public:
  TouchedOwners(const FunctionDecl& fd, const ASTContext& ctx, std::set<std::string>& out)
      : ctx_(ctx), pm_(const_cast<ASTContext&>(ctx).getParentMapContext()), out_(out) {
    ShouldVisitTemplateInstantiations = true;
    ShouldVisitImplicitCode = true;
    for (const ParmVarDecl* p : fd.parameters()) params_.insert(p);
  }

  bool VisitDeclRefExpr(DeclRefExpr* e) override {
    if (const auto* p = dyn_cast<ParmVarDecl>(e->getDecl()); p != nullptr && params_.contains(p)) touch(e);
    return true;
  }
  bool VisitCXXThisExpr(CXXThisExpr* e) override {
    touch(e);
    return true;
  }

 private:
  void collect(QualType t) {
    std::set<const CXXRecordDecl*> seen;
    collectOwnerTypes(t, ctx_, out_, seen);
  }
  const Expr* parent(const Expr* e) const {
    DynTypedNodeList ps = pm_.getParents(*e);
    return ps.size() == 1 ? ps[0].get<Expr>() : nullptr;
  }
  void touch(const Expr* cur) {
    for (;;) {
      const Expr* up = parent(cur);
      if (up == nullptr) return collect(cur->getType());  // returned, stored, a condition ...
      if (isa<ParenExpr>(up)) {
        cur = up;
        continue;
      }
      if (const auto* ic = dyn_cast<ImplicitCastExpr>(up)) {
        // Adding const, or loading a pointer only to reach through it with `->`.
        const auto* m = dyn_cast_or_null<MemberExpr>(parent(ic));
        if (ic->getCastKind() == CK_NoOp ||
            (ic->getCastKind() == CK_LValueToRValue && cur->getType()->isPointerType() && m != nullptr && m->isArrow() &&
             m->getBase() == ic)) {
          cur = up;
          continue;
        }
        return collect(cur->getType());
      }
      if (const auto* m = dyn_cast<MemberExpr>(up); m != nullptr && m->getBase() == cur) {
        if (isa<FieldDecl>(m->getMemberDecl())) {
          cur = up;
          continue;
        }
        if (const auto* md = dyn_cast<CXXMethodDecl>(m->getMemberDecl())) {
          const auto* call = dyn_cast_or_null<CXXMemberCallExpr>(parent(m));
          if (call != nullptr && call->getCallee()->IgnoreParens() == m && judgedOnItsOwn(md, ctx_)) return;
          return collect(cur->getType());
        }
        return;  // a static member or an enumerator: the object is not used
      }
      if (const auto* call = dyn_cast<CallExpr>(up)) {
        if (call->getCallee()->IgnoreParenImpCasts() != cur && judgedOnItsOwn(call->getDirectCallee(), ctx_)) return;
        return collect(cur->getType());
      }
      if (const auto* ctor = dyn_cast<CXXConstructExpr>(up)) {
        if (judgedOnItsOwn(ctor->getConstructor(), ctx_)) return;
        return collect(cur->getType());
      }
      return collect(cur->getType());
    }
  }

  const ASTContext& ctx_;
  ParentMapContext& pm_;
  std::set<std::string>& out_;
  std::set<const ParmVarDecl*> params_;
};

// the functions whose owners still come from the whole types of their
// parameters and class: constructors, destructors and assignments (they touch
// every field, also implicitly), lambdas (their captures are fields of the
// closure), and functions without a body.
bool ownersFromWholeTypes(const FunctionDecl& fd) {
  if (fd.getBody() == nullptr || fd.isDefaulted()) return true;
  if (isa<CXXConstructorDecl, CXXDestructorDecl>(fd)) return true;
  if (const auto* md = dyn_cast<CXXMethodDecl>(&fd))
    return md->isCopyAssignmentOperator() || md->isMoveAssignmentOperator() || md->getParent()->isLambda();
  return false;
}

}  // namespace

}  // namespace localcheck

using namespace localcheck;

void staticOwnerOrigins(const VarDecl& v, const TrustList& trust, FunctionFacts& f) {
  if (v.getInit() == nullptr) return;
  const ASTContext& ctx = v.getASTContext();
  std::set<std::string> assumed;
  TypeRules types(ctx, trust, assumed);
  OwnerOriginFinder finder(ctx, types, f);
  finder.TraverseStmt(const_cast<Expr*>(v.getInit()));
}

void ownerOrigins(const FunctionDecl& fd, const TrustList& trust, FunctionFacts& f) {
  const ASTContext& ctx = fd.getASTContext();
  std::set<const CXXRecordDecl*> seen;
  if (ownersFromWholeTypes(fd)) {
    for (const ParmVarDecl* p : fd.parameters()) collectOwnerTypes(p->getType(), ctx, f.ownerTypes, seen);
    if (const auto* md = dyn_cast<CXXMethodDecl>(&fd); md != nullptr && objectMember(md))
      collectOwnerTypes(ctx.getCanonicalTagType(md->getParent()), ctx, f.ownerTypes, seen);
  } else {
    // An object passed by value is destroyed at the end: all of it is touched.
    // A pointer or a reference is followed where it is used.
    for (const ParmVarDecl* p : fd.parameters())
      if (!p->getType()->isReferenceType() && !p->getType()->isPointerType())
        collectOwnerTypes(p->getType(), ctx, f.ownerTypes, seen);
    TouchedOwners(fd, ctx, f.ownerTypes).TraverseStmt(const_cast<Stmt*>(fd.getBody()));
  }
  std::set<std::string> assumed;
  TypeRules types(ctx, trust, assumed);
  OwnerOriginFinder finder(ctx, types, f);
  if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd))
    for (const CXXCtorInitializer* init : ctor->inits())
      if (init->getInit() != nullptr) finder.TraverseStmt(const_cast<Expr*>(init->getInit()));
  if (fd.getBody() != nullptr) finder.TraverseStmt(const_cast<Stmt*>(fd.getBody()));
}

}  // namespace pork
