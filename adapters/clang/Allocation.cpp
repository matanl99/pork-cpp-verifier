#include "Allocation.hpp"

#include <optional>
#include <clang/AST/ASTContext.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DynamicRecursiveASTVisitor.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/StmtCXX.h>

#include <set>

#include "Dispatch.hpp"
#include "FunctionPointer.hpp"
#include "LibraryOrigin.hpp"
#include "LocalCheck.hpp"
#include "PorkHeader.hpp"
#include "StdAlloc.hpp"
#include "StdThrows.hpp"

namespace pork {

using namespace clang;

namespace {

// The std class a declaration's record is, by the list's names
// ("std::vector", "__gnu_cxx::__normal_iterator"), or "".
std::string stdClassName(const CXXRecordDecl& rd) {
  const CXXRecordDecl* r = &rd;
  if (const auto* s = dyn_cast<ClassTemplateSpecializationDecl>(r))
    return s->getSpecializedTemplate()->getQualifiedNameAsString();
  return r->getQualifiedNameAsString();
}

// A member's name as the list writes it: `operator bool`, and a conversion
// to a class by the class's name without std:: (`operator basic_string_view`).
std::string memberName(const CXXMethodDecl& md) {
  const auto* conv = dyn_cast<CXXConversionDecl>(&md);
  if (conv == nullptr) return md.getNameAsString();
  QualType to = conv->getConversionType().getNonReferenceType().getCanonicalType();
  if (const CXXRecordDecl* rd = to->getAsCXXRecordDecl()) {
    std::string cls = stdClassName(*rd);
    return "operator " + cls.substr(cls.rfind("::") + 2);
  }
  return "operator " + to.getUnqualifiedType().getAsString(md.getASTContext().getPrintingPolicy());
}

bool contractFunction(const FunctionDecl& f) {
  for (Annotation a : {Annotation::pre, Annotation::throwsIf, Annotation::provedFor, Annotation::proofValue,
                       Annotation::post, Annotation::unchanged, Annotation::old, Annotation::depends,
                       Annotation::dependsResult, Annotation::loopInvariant})
    if (hasAnnotation(f, a)) return true;
  return false;
}

bool scalarParameter(QualType t) {
  t = t.getNonReferenceType().getCanonicalType();
  return t->isScalarType();
}

class Collector : public DynamicRecursiveASTVisitor {
 public:
  Collector(const FunctionDecl& fd, const TrustList& trust)
      : fd_(fd), ctx_(fd.getASTContext()), trust_(trust), throws_(fd.getASTContext()) {
    ShouldVisitImplicitCode = true;
    ShouldVisitTemplateInstantiations = true;
  }

  std::vector<AllocEvent> run() {
    if (!fd_.hasBody()) return {};
    expanded_.insert(fd_.getCanonicalDecl());
    body(fd_, fd_.getLocation());
    return std::move(events_);
  }

  // Pork's contract functions (PORK_PRE, PORK_POST, ...) exist only for
  // the analysis: the macros expand to nothing in a build, so neither the
  // call nor its conditions run.
  bool TraverseCallExpr(CallExpr* c) override {
    if (const FunctionDecl* f = c->getDirectCallee(); f != nullptr && contractFunction(*f)) return true;
    return DynamicRecursiveASTVisitor::TraverseCallExpr(c);
  }
  // Unevaluated operands run nothing (STN-18, STN-176): sizeof, alignof,
  // noexcept, a typeid of a type that is not polymorphic, decltype and a
  // requires-expression.
  bool TraverseUnaryExprOrTypeTraitExpr(UnaryExprOrTypeTraitExpr*) override { return true; }
  bool TraverseCXXNoexceptExpr(CXXNoexceptExpr*) override { return true; }
  bool TraverseRequiresExpr(RequiresExpr*) override { return true; }
  bool TraverseCXXTypeidExpr(CXXTypeidExpr* e) override {
    return e->isPotentiallyEvaluated() ? DynamicRecursiveASTVisitor::TraverseCXXTypeidExpr(e) : true;
  }
  bool TraverseDecltypeTypeLoc(DecltypeTypeLoc, bool) override { return true; }
  bool TraverseTypeOfExprTypeLoc(TypeOfExprTypeLoc, bool) override { return true; }
  bool VisitCoroutineBodyStmt(CoroutineBodyStmt* s) override {  // item 4
    own("coroutine frame", s->getBeginLoc());
    return true;
  }
  bool VisitCXXNewExpr(CXXNewExpr* e) override {  // item 1
    const FunctionDecl* op = e->getOperatorNew();
    if (e->getNumPlacementArgs() > 0 && op != nullptr && op->isReservedGlobalPlacementOperator()) return true;
    own("new " + e->getAllocatedType().getAsString(ctx_.getPrintingPolicy()), e->getBeginLoc());
    return true;
  }
  bool VisitCXXDeleteExpr(CXXDeleteExpr* e) override {
    // In a template pattern (a generic lambda's body) the operand may be
    // type-dependent: the destructor is not known, and may allocate.
    if (e->getDestroyedType().isNull()) {
      own("delete of a type-dependent operand", e->getBeginLoc());
      return true;
    }
    destroy(e->getDestroyedType(), e->getBeginLoc());
    // A program's own operator delete (STN-185) is followed.
    // So is a global one from <new> when the unit declares its own (call()).
    if (const FunctionDecl* op = e->getOperatorDelete();
        op != nullptr && (!library::systemDeclaration(*op) || libraryDeallocation(*op).has_value()))
      call(*op, e->getBeginLoc(), true, {});
    return true;
  }
  bool VisitCXXThrowExpr(CXXThrowExpr* e) override {  // item 3
    own("throw", e->getBeginLoc());
    return true;
  }
  bool VisitCallExpr(CallExpr* c) override {
    const FunctionDecl* callee = c->getDirectCallee();
    if (callee == nullptr) {
      if (isa<CXXPseudoDestructorExpr>(c->getCallee()->IgnoreParens())) return true;
      // Item 8: a local function pointer or parameter whose targets are
      // known (STN-203, STN-223) follows each of them.
      if (const VarDecl* p = pointerCalleeOf(*c))
        if (auto targets = pointerTargets(*p)) {
          for (const FunctionDecl* target : *targets) call(*target, c->getBeginLoc(), false, {});
          return true;
        }
      own("a call through a pointer", c->getBeginLoc());
      return true;
    }
    std::vector<const Expr*> args;
    const Expr* object = nullptr;
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c)) object = mc->getImplicitObjectArgument();
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(c); oc != nullptr && isa<CXXMethodDecl>(callee))
      object = oc->getArg(0);
    if (object != nullptr && !isa<CXXOperatorCallExpr>(c)) args.push_back(object);
    for (const Expr* a : c->arguments()) args.push_back(a);
    if (const auto* md = dyn_cast<CXXMethodDecl>(callee);
        md != nullptr && !library::usesThrowTables(*md) && isDispatch(*c, *md, object)) {
      dispatch(*md, c->getBeginLoc());
      return true;
    }
    call(*callee, c->getBeginLoc(), false, args);
    return true;
  }
  bool VisitCXXConstructExpr(CXXConstructExpr* e) override {
    const CXXConstructorDecl* ctor = e->getConstructor();
    if (ctor == nullptr || ctor->isTrivial()) return true;
    std::vector<const Expr*> args(e->arg_begin(), e->arg_end());
    call(*ctor, e->getBeginLoc(), !isa<CXXTemporaryObjectExpr>(e) && e->getParenOrBraceRange().isInvalid(), args);
    return true;
  }
  bool VisitCXXInheritedCtorInitExpr(CXXInheritedCtorInitExpr* e) override {
    if (const CXXConstructorDecl* ctor = e->getConstructor()) call(*ctor, e->getBeginLoc(), true, {});
    return true;
  }
  bool VisitCXXBindTemporaryExpr(CXXBindTemporaryExpr* e) override {
    destroy(e->getType(), e->getBeginLoc());
    return true;
  }
  bool VisitVarDecl(VarDecl* v) override {
    if (isa<ParmVarDecl>(v) || v->getType()->isReferenceType()) return true;
    if (v->hasLocalStorage()) {
      destroy(v->getType(), v->getLocation());
      return true;
    }
    // Item 9: a static or thread_local local whose destructor is not
    // trivial: the runtime registers it.
    if (v->isLocalVarDecl() && needsDestruction(v->getType()))
      own(std::string(v->getTLSKind() != VarDecl::TLS_None ? "thread_local" : "static") + " local '" +
              v->getNameAsString() + "' (its destructor is registered)",
          v->getLocation());
    return true;
  }
  bool TraverseCXXDefaultArgExpr(CXXDefaultArgExpr* e) override {
    if (Expr* x = e->getExpr()) TraverseStmt(x);
    return true;
  }
  bool TraverseCXXDefaultInitExpr(CXXDefaultInitExpr* e) override {
    if (Expr* x = e->getExpr()) TraverseStmt(x);
    return true;
  }

 private:
  bool needsDestruction(QualType t) const {
    if (t.isNull()) return false;
    t = ctx_.getBaseElementType(t.getNonReferenceType());
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    return rd != nullptr && rd->hasDefinition() && !rd->hasTrivialDestructor();
  }

  // The body of `f` (written or implicit) as part of the function: its
  // constructor initializers, its statements, and for a destructor the
  // destruction of its bases and fields after them.
  void body(const FunctionDecl& f, SourceLocation at) {
    if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&f))
      for (const CXXCtorInitializer* init : ctor->inits())
        if (Expr* e = init->getInit()) TraverseStmt(e);
    if (Stmt* b = f.getBody()) TraverseStmt(b);
    // The function's own by-value parameters end here.
    for (const ParmVarDecl* p : f.parameters()) destroy(p->getType(), p->getLocation(), true);
    if (const auto* dtor = dyn_cast<CXXDestructorDecl>(&f)) members(*dtor->getParent(), at);
  }

  void members(const CXXRecordDecl& rd, SourceLocation at) {
    for (const FieldDecl* f : rd.fields()) destroy(f->getType(), at);
    for (const CXXBaseSpecifier& b : rd.bases()) destroy(b.getType(), at);
  }

  // STN-270: destroying an object of type t, implicit at `at`.
  void destroy(QualType t, SourceLocation at, bool implicit = true) {
    if (!needsDestruction(t)) return;
    const CXXRecordDecl* rd = ctx_.getBaseElementType(t.getNonReferenceType())->getAsCXXRecordDecl()->getDefinition();
    if (library::systemDeclaration(*rd)) {
      const std::string cls = stdClassName(*rd);
      if (stdAllocList().erased.contains(cls)) {
        own(cls + "::~" + cls.substr(cls.rfind("::") + 2) + " (destroys a type it does not name)", at, implicit);
        return;
      }
      // The destructor of a std type is listed (STN-271); its elements'
      // destructors are followed.
      elements(*rd, at);
      return;
    }
    const CXXDestructorDecl* dtor = rd->getDestructor();
    if (dtor == nullptr) return;
    call(*dtor, at, implicit, {});
  }

  void elements(const CXXRecordDecl& rd, SourceLocation at) {
    if (!seenTypes_.insert(&rd).second) return;
    if (const auto* s = dyn_cast<ClassTemplateSpecializationDecl>(&rd))
      for (const TemplateArgument& a : s->getTemplateArgs().asArray())
        if (a.getKind() == TemplateArgument::Type) destroy(a.getAsType(), at);
  }

  void dispatch(const CXXMethodDecl& md, SourceLocation at) {
    // Item 8: only a class with internal linkage has every override in
    // its unit; the call then follows each of them (core).
    const CXXRecordDecl* rd = md.getParent();
    if (rd != nullptr && !rd->isExternallyVisible()) {
      AllocEvent e = event(AllocEvent::Kind::closed, md.getQualifiedNameAsString(), at, false);
      e.usr = usrOf(md);
      events_.push_back(std::move(e));
      return;
    }
    own("dispatch " + md.getQualifiedNameAsString(), at);
  }

  bool trusted(const FunctionDecl& f) const {
    for (const FunctionDecl* r : f.redecls())
      if (hasAnnotation(*r, Annotation::trusted)) return true;
    return trust_.trustsFunction(f.getQualifiedNameAsString()) || trust_.trustsFunction(trustName(f));
  }

  // The move constructor, or a move assignment of a class whose allocator
  // is std::allocator, which propagates on move assignment
  // ([allocator.members]), so the target takes the source's storage
  // ([container.alloc.reqmts]). Another allocator may make the target
  // allocate and move the elements one by one.
  static bool moves(const CXXMethodDecl& md) {
    if (const auto* c = dyn_cast<CXXConstructorDecl>(&md)) return c->isMoveConstructor();
    if (!md.isMoveAssignmentOperator()) return false;
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(md.getParent());
    if (spec == nullptr) return false;
    const TemplateParameterList* params = spec->getSpecializedTemplate()->getTemplateParameters();
    const TemplateArgumentList& args = spec->getTemplateArgs();
    for (unsigned i = 0; i < params->size() && i < args.size(); ++i) {
      if (params->getParam(i)->getName() != "_Alloc") continue;
      if (args[i].getKind() != TemplateArgument::Type) return false;
      const CXXRecordDecl* a = args[i].getAsType()->getAsCXXRecordDecl();
      return a != nullptr && a->getQualifiedNameAsString() == "std::allocator";
    }
    return false;
  }

  // A library function: allocates unless listed (STN-271), and a listed
  // one that may throw allocates its exception.
  void library(const FunctionDecl& f, SourceLocation at, bool implicit, llvm::ArrayRef<const Expr*> args) {
    const std::string name = trustName(f);
    const StdAllocLine* line = nullptr;
    if (const auto* md = dyn_cast<CXXMethodDecl>(&f)) {
      const std::string cls = stdClassName(*md->getParent());
      const std::string member = isa<CXXConstructorDecl>(md) ? cls.substr(cls.rfind("::") + 2) : memberName(*md);
      line = stdAllocList().member(cls, member, md->getNumParams(), isa<CXXConstructorDecl>(md), moves(*md));
    } else {
      for (const StdAllocLine* l : stdAllocList().function(name))
        if (fits(*l, f)) {
          line = l;
          break;
        }
    }
    if (line == nullptr) {
      own(named(f, name, implicit), at, implicit);
      return;
    }
    if (stdCallMayThrow(f, args, throws_)) {
      own(named(f, name, implicit) + " (may throw)", at, implicit);
      return;
    }
    if (line->destroys)
      if (const auto* md = dyn_cast<CXXMethodDecl>(&f)) elements(*md->getParent(), at);
    if (line->elements) elementOperations(f, at);
  }

  // STN-271 `elements`: the operation copies, moves, constructs, compares,
  // assigns, destroys or calls values of the types it is instantiated
  // with. Each such type's operations are followed: for a member, the
  // class's type arguments; for a function, its template arguments and
  // its parameters' types.
  void elementOperations(const FunctionDecl& f, SourceLocation at) {
    if (const auto* md = dyn_cast<CXXMethodDecl>(&f)) {
      if (const auto* s = dyn_cast<ClassTemplateSpecializationDecl>(md->getParent()))
        for (const TemplateArgument& a : s->getTemplateArgs().asArray())
          if (a.getKind() == TemplateArgument::Type) operations(a.getAsType(), at);
      return;
    }
    if (const TemplateArgumentList* args = f.getTemplateSpecializationArgs())
      for (const TemplateArgument& a : args->asArray())
        if (a.getKind() == TemplateArgument::Type) operations(a.getAsType(), at);
    for (const ParmVarDecl* p : f.parameters()) operations(p->getType(), at);
  }

  // Every operation of a value of type t that a library operation may
  // perform. A scalar has none that allocate. A pointer stands for what
  // it points to (an algorithm compares *it), a pointer to function is
  // a call through a pointer. A view or iterator class listed whole
  // (STN-271 `class`) stands for its first type argument, its value
  // type; any other std class may allocate. A program class (also a
  // lambda) has its constructors, assignments, comparisons, call
  // operators and destructor followed, and its fields and bases, which
  // stand for the members the compiler writes.
  void operations(QualType t, SourceLocation at) {
    t = ctx_.getBaseElementType(t.getNonReferenceType()).getUnqualifiedType();
    if (t->isFunctionPointerType() || t->isFunctionType() || t->isMemberFunctionPointerType()) {
      own("a call through a pointer", at, true);
      return;
    }
    if (const PointerType* p = t->getAs<PointerType>()) {
      operations(p->getPointeeType(), at);
      return;
    }
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr) return;
    rd = rd->getDefinition();
    if (rd == nullptr || !operated_.insert(rd).second) return;
    if (library::systemDeclaration(*rd)) {
      const std::string cls = stdClassName(*rd);
      if (!stdAllocList().classes.contains(cls)) {
        own(cls + " (operations on its values)", at, true);
        return;
      }
      if (const auto* s = dyn_cast<ClassTemplateSpecializationDecl>(rd))
        for (const TemplateArgument& a : s->getTemplateArgs().asArray())
          if (a.getKind() == TemplateArgument::Type) {
            operations(a.getAsType(), at);
            break;
          }
      return;
    }
    for (const CXXMethodDecl* m : rd->methods())
      if (!m->isDeleted() && elementOperation(*m)) call(*m, at, true, {});
    for (const FunctionTemplateDecl* ft : memberTemplates(*rd))
      for (const FunctionDecl* s : ft->specializations())
        if (elementOperation(*s)) call(*s, at, true, {});
    for (const FriendDecl* fr : rd->friends())
      if (const auto* fd = dyn_cast_or_null<FunctionDecl>(fr->getFriendDecl()); fd != nullptr && comparison(*fd))
        call(*fd, at, true, {});
    freeComparisons(*rd, at);
    destroy(t, at);
    for (const FieldDecl* fd : rd->fields()) operations(fd->getType(), at);
    for (const CXXBaseSpecifier& b : rd->bases()) operations(b.getType(), at);
  }

  // An operation a library function may perform on an element: a
  // constructor, an assignment, a comparison or a call operator (the
  // destructor is followed apart). Other members, also instances of
  // member templates, are not.
  static bool elementOperation(const FunctionDecl& f) {
    if (isa<CXXDestructorDecl>(f)) return false;
    if (isa<CXXConstructorDecl>(f)) return true;
    const OverloadedOperatorKind op = f.getOverloadedOperator();
    return op == OO_Equal || op == OO_Call || comparison(f);
  }

  static bool comparison(const FunctionDecl& f) {
    switch (f.getOverloadedOperator()) {
      case OO_EqualEqual:
      case OO_ExclaimEqual:
      case OO_Less:
      case OO_Greater:
      case OO_LessEqual:
      case OO_GreaterEqual:
      case OO_Spaceship:
        return true;
      default:
        return false;
    }
  }

  static std::vector<const FunctionTemplateDecl*> memberTemplates(const CXXRecordDecl& rd) {
    std::vector<const FunctionTemplateDecl*> out;
    for (const Decl* d : rd.decls())
      if (const auto* ft = dyn_cast<FunctionTemplateDecl>(d)) out.push_back(ft);
    return out;
  }

  // The comparison operators of the class's namespace that take it, and
  // the instances of such operator templates.
  void freeComparisons(const CXXRecordDecl& rd, SourceLocation at) {
    const DeclContext* ns = rd.getEnclosingNamespaceContext()->getRedeclContext();
    auto takes = [&](const FunctionDecl& f) {
      for (const ParmVarDecl* p : f.parameters())
        if (const CXXRecordDecl* r = p->getType().getNonReferenceType()->getAsCXXRecordDecl();
            r != nullptr && r->getCanonicalDecl() == rd.getCanonicalDecl())
          return true;
      return false;
    };
    for (OverloadedOperatorKind op : {OO_EqualEqual, OO_ExclaimEqual, OO_Less, OO_Greater, OO_LessEqual,
                                      OO_GreaterEqual, OO_Spaceship})
      for (const NamedDecl* d : ns->lookup(ctx_.DeclarationNames.getCXXOperatorName(op))) {
        if (const auto* fd = dyn_cast<FunctionDecl>(d); fd != nullptr && takes(*fd)) call(*fd, at, true, {});
        if (const auto* ft = dyn_cast<FunctionTemplateDecl>(d))
          for (const FunctionDecl* s : ft->specializations())
            if (takes(*s)) call(*s, at, true, {});
      }
  }

  // The parameter conditions of a `function` line.
  // A global replaceable operator delete without a definition here: true
  // when it is the library's, false when the unit declares one of its own;
  // nullopt for any other function.
  std::optional<bool> libraryDeallocation(const FunctionDecl& f) {
    const OverloadedOperatorKind op = f.getOverloadedOperator();
    if ((op != OO_Delete && op != OO_Array_Delete) || !f.isReplaceableGlobalAllocationFunction() ||
        f.getDefinition() != nullptr)
      return std::nullopt;
    // A declaration of the program's own global operator delete, of any
    // form, may be a replacement defined in another unit, which the
    // library's other forms call ([new.delete.single]: the sized one calls
    // the unsized one): then no form is the library's, also one that
    // <new> declares, which the library summary would otherwise take.
    if (!ownDeallocation_) {
      ownDeallocation_ = false;
      for (OverloadedOperatorKind k : {OO_Delete, OO_Array_Delete})
        for (const NamedDecl* d : ctx_.getTranslationUnitDecl()->lookup(ctx_.DeclarationNames.getCXXOperatorName(k)))
          if (const auto* fd = dyn_cast<FunctionDecl>(d))
            for (const FunctionDecl* r : fd->redecls())
              if (!r->isImplicit() && !library::systemDeclaration(*r)) ownDeallocation_ = true;
    }
    return !*ownDeallocation_;
  }
  std::optional<bool> ownDeallocation_{};

  bool fits(const StdAllocLine& l, const FunctionDecl& f) const {
    if (!l.scalars && l.on.empty()) return true;
    for (const ParmVarDecl* p : f.parameters()) {
      if (scalarParameter(p->getType())) continue;
      if (l.scalars) return false;
      const CXXRecordDecl* rd = p->getType().getNonReferenceType()->getAsCXXRecordDecl();
      if (rd == nullptr || !l.on.contains(stdClassName(*rd))) return false;
    }
    return true;
  }

  void call(const FunctionDecl& f, SourceLocation at, bool implicit, llvm::ArrayRef<const Expr*> args) {
    // STN-270: the release of storage by the library's global operator
    // delete is no allocation, also when the compiler declares it itself
    // ([basic.stc.dynamic.general]: no header, so no system location)
    // and a trust file names it. A program's own replacement has a body
    // and is followed (STN-185).
    if (auto library = libraryDeallocation(f)) {
      if (!*library) own(named(f, f.getQualifiedNameAsString(), implicit) + " (may be the program's own)", at, implicit);
      return;
    }
    if (unsigned id = f.getBuiltinID()) {
      // getName returns a std::string: keep it, a StringRef would dangle.
      const std::string n = ctx_.BuiltinInfo.getName(id);
      if (n.contains("alloc") || n.contains("operator_new")) own(n, at, implicit);
      return;
    }
    // A special member the compiler writes (also of a std class, such as
    // std::array's copy assignment) is its members' operations: followed.
    // In the library only a member the compiler declares itself counts: one
    // the library writes `= default` goes by the list.
    if (const auto* sm = dyn_cast<CXXMethodDecl>(&f);
        sm != nullptr && !sm->isUserProvided() && (sm->isImplicit() || !library::usesThrowTables(f))) {
      const FunctionDecl* def = f.getDefinition();
      if (def != nullptr && expanded_.insert(def->getCanonicalDecl()).second) body(*def, at);
      if (def == nullptr)
        if (const auto* dtor = dyn_cast<CXXDestructorDecl>(sm)) members(*dtor->getParent(), at);
      if (def != nullptr || isa<CXXDestructorDecl>(sm)) return;
    }
    if (library::usesThrowTables(f) && !library::programDefinition(f)) {
      library(f, at, implicit, args);
      return;
    }
    if (hasAnnotation(f, Annotation::noAlloc) && trusted(f) && !f.hasBody()) {  // STN-272: believed
      events_.push_back(event(AllocEvent::Kind::assumed, f.getQualifiedNameAsString(), at, implicit));
      return;
    }
    if (trusted(f) && !f.hasBody()) {
      own(named(f, f.getQualifiedNameAsString(), implicit) + " (trusted)", at, implicit);
      return;
    }
    // A lambda's call operator, a member of a local class, and a special
    // member the compiler writes have no facts of their own: their bodies
    // are part of this function.
    const auto* md = dyn_cast<CXXMethodDecl>(&f);
    const FunctionDecl* def = f.getDefinition();
    if (md != nullptr && def != nullptr &&
        (md->getParent()->isLambda() || md->getParent()->isLocalClass() || !def->isUserProvided())) {
      if (expanded_.insert(def->getCanonicalDecl()).second) body(*def, at);
      return;
    }
    if (md != nullptr && def == nullptr && !md->isUserProvided()) {
      // An implicit member not defined in this unit: its parts are.
      if (const auto* dtor = dyn_cast<CXXDestructorDecl>(md)) members(*dtor->getParent(), at);
      return;
    }
    AllocEvent e = event(AllocEvent::Kind::call, named(f, f.getQualifiedNameAsString(), implicit), at, implicit);
    e.usr = usrOf(f);
    events_.push_back(std::move(e));
  }

  // STN-270: an implicit call is named with its signature.
  std::string named(const FunctionDecl& f, std::string name, bool implicit) const {
    if (!implicit) return name;
    std::string sig = "(";
    PrintingPolicy pp = ctx_.getPrintingPolicy();
    pp.FullyQualifiedName = true;
    pp.SuppressScope = false;
    for (unsigned i = 0; i < f.getNumParams(); ++i)
      sig += (i == 0 ? "" : ", ") + f.getParamDecl(i)->getType().getAsString(pp);
    return name + sig + ")";
  }

  void own(std::string what, SourceLocation at, bool implicit = false) {
    events_.push_back(event(AllocEvent::Kind::own, std::move(what), at, implicit));
  }

  AllocEvent event(AllocEvent::Kind kind, std::string what, SourceLocation at, bool implicit) const {
    AllocEvent e;
    e.kind = kind;
    e.what = std::move(what);
    e.implicit = implicit;
    PresumedLoc p = ctx_.getSourceManager().getPresumedLoc(ctx_.getSourceManager().getExpansionLoc(at));
    if (p.isValid()) {
      e.file = p.getFilename();
      e.line = p.getLine();
    }
    return e;
  }

  const FunctionDecl& fd_;
  ASTContext& ctx_;
  const TrustList& trust_;
  ProgramThrows throws_;
  std::vector<AllocEvent> events_;
  std::set<const FunctionDecl*> expanded_;
  std::set<const CXXRecordDecl*> seenTypes_;
  std::set<const CXXRecordDecl*> operated_;
};

}  // namespace

std::vector<AllocEvent> allocationEvents(const FunctionDecl& fd, const TrustList& trust) {
  return Collector(fd, trust).run();
}

}  // namespace pork
