#include "ConditionWait.hpp"
#include "ArrayData.hpp"
#include "LibraryOrigin.hpp"
#include "FunctionPointer.hpp"
#include "LocalCheck.hpp"
#include "PorkHeader.hpp"
#include "LockedStatic.hpp"
#include "LockRegions.hpp"
#include "LiveAfter.hpp"
#include "NoReturn.hpp"
#include "CompositionRoot.hpp"
#include "MainArgs.hpp"

#include "Assert.hpp"
#include "Comparators.hpp"
#include "OwnException.hpp"
#include "Dispatch.hpp"
#include "StdIterator.hpp"
#include "ArrayPositions.hpp"
#include "HintAttributes.hpp"
#include "EnumSwitch.hpp"
#include "TryPaths.hpp"
#include "Memset.hpp"
#include "TemplateArgs.hpp"
#include "LoanCheck.hpp"
#include "Lookup.hpp"
#include "Move.hpp"
#include "OwningField.hpp"
#include "PlainAggregate.hpp"
#include "ViewType.hpp"

#include "Span.hpp"
#include "StdOutput.hpp"
#include "PortArray.hpp"
#include "StringLiteralArg.hpp"
#include "VectorBool.hpp"

#include "Assumptions.hpp"
#include "Initialization.hpp"
#include "OwnerOrigins.hpp"
#include "TypeRules.hpp"
#include "Checker.hpp"

#include <clang/AST/Attr.h>
#include <clang/AST/CXXInheritance.h>
#include <clang/AST/FormatString.h>
#include <clang/AST/ParentMap.h>
#include <clang/AST/ParentMapContext.h>
#include <clang/AST/DynamicRecursiveASTVisitor.h>
#include <clang/Analysis/Analyses/LiveVariables.h>
#include <clang/Analysis/Analyses/PostOrderCFGView.h>
#include <clang/Analysis/Analyses/UninitializedValues.h>
#include <clang/Analysis/AnalysisDeclContext.h>
#include <clang/Analysis/CFG.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/StmtCXX.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/Stmt.h>
#include <clang/Basic/SourceManager.h>
#include <llvm/Support/Path.h>
#include <clang/UnifiedSymbolResolution/USRGeneration.h>
#include <llvm/ADT/SmallString.h>
#include <llvm/Support/raw_ostream.h>

#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <vector>

using namespace clang;

namespace pork {

using namespace localcheck;

std::string usrOf(const Decl& d) {
  llvm::SmallString<128> buf;
  if (index::generateUSRForDecl(&d, buf)) return {};  // true = misslyckades
  std::string usr(buf);
  // A declaration with internal linkage (`static`, an unnamed namespace)
  // has the name of its file in the USR, without the directory: two
  // `static int divisor()` in left/unit.cpp and right/unit.cpp would be one
  // function. The file's whole path tells them apart, and for a function
  // in a header the unit's too: each unit that includes it has its own
  // (with its own macros, as `#define VALUE 0` before the #include). A
  // constant in a header keeps one USR, so that an inline function that
  // uses it with another value in another unit breaks the one definition
  // rule (STN-94).
  if (usr.starts_with("c:") && !usr.starts_with("c:@")) {
    const SourceManager& sm = d.getASTContext().getSourceManager();
    FileID id = sm.getFileID(sm.getExpansionLoc(d.getLocation()));
    if (OptionalFileEntryRef fe = sm.getFileEntryRefForID(id)) {
      llvm::StringRef real = fe->getFileEntry().tryGetRealPathName();
      llvm::StringRef base = llvm::sys::path::filename(fe->getName());
      if (!real.empty() && !base.empty() && llvm::StringRef(usr).substr(2).starts_with(base) &&
          usr.size() > 2 + base.size() && usr[2 + base.size()] == '@') {
        std::string where = real.str();
        if (id != sm.getMainFileID() && isa<FunctionDecl>(d))
          if (OptionalFileEntryRef main = sm.getFileEntryRefForID(sm.getMainFileID()))
            where = main->getFileEntry().tryGetRealPathName().str() + "|" + where;
        usr = "c:" + where + usr.substr(2 + base.size());
      }
    }
  }
  return usr;
}

std::string displayName(const FunctionDecl& fd) {
  std::string out;
  llvm::raw_string_ostream os(out);
  // An inheriting constructor carries the name of the constructor it
  // inherits ("Derived::Base"): it is shown as the constructor of its own
  // class it is, with where it comes from.
  if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd); ctor != nullptr && ctor->isInheritingConstructor()) {
    os << recordName(*ctor->getParent()) << "::" << ctor->getParent()->getName() << " (inherited from "
       << displayName(*ctor->getInheritedConstructor().getConstructor()) << ")";
    return out;
  }
  fd.getNameForDiagnostic(os, fd.getASTContext().getPrintingPolicy(), /*Qualified=*/true);
  return out;
}

bool isContractHelper(const FunctionDecl& fd) {
  for (Annotation a : {Annotation::pre, Annotation::throwsIf, Annotation::provedFor, Annotation::post, Annotation::unchanged,
                       Annotation::old, Annotation::depends, Annotation::dependsResult, Annotation::loopInvariant,
                       Annotation::active})
    if (hasAnnotation(fd, a)) return true;
  return false;
}

const CallExpr* flowRequirement(const Stmt* s, bool* result) {
  const auto* e = dyn_cast_or_null<Expr>(s);
  if (e == nullptr) return nullptr;
  e = e->IgnoreParens();
  if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr()->IgnoreParens();
  const auto* c = dyn_cast<CallExpr>(e);
  if (c == nullptr) return nullptr;
  const FunctionDecl* callee = c->getDirectCallee();
  if (callee == nullptr) return nullptr;
  // STN-256: the called function itself (an explicit specialization is not
  // pork's template); hasAnnotation looks at the template of an instance.
  bool r = hasAnnotation(*callee, Annotation::dependsResult);
  if (!r && !hasAnnotation(*callee, Annotation::depends)) return nullptr;
  if (result != nullptr) *result = r;
  return c;
}

namespace localcheck {

// std::unique_ptr<T, D> (STN-69, STN-90).
bool isUniquePtrType(QualType t) {
  const auto* rd = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  return rd != nullptr && rd->getSpecializedTemplate()->getQualifiedNameAsString() == "std::unique_ptr";
}

// STN-196, STN-197: std::indirect and std::polymorphic, empty (valueless)
// only after a move from them.
bool isValuelessOwnerType(QualType t) {
  const auto* rd = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (rd == nullptr) return false;
  std::string n = rd->getSpecializedTemplate()->getQualifiedNameAsString();
  return n == "std::indirect" || n == "std::polymorphic";
}

// STN-88: std-mallar med delat ägande (libstdc++ har baserna __shared_ptr och __weak_ptr).
bool sharedOwnership(const std::string& tmpl) {
  return tmpl == "std::shared_ptr" || tmpl == "std::__shared_ptr" || tmpl == "std::weak_ptr" ||
         tmpl == "std::__weak_ptr" || tmpl == "std::enable_shared_from_this";
}

// STN-88: a shared owner, its own category (not a plain value type): copies
// share one object, which only reads reach. enable_shared_from_this is not
// one (it stays rejected).
bool sharedOwnerTemplate(const std::string& tmpl) {
  return sharedOwnership(tmpl) && tmpl != "std::enable_shared_from_this";
}

// STN-88: std::shared_ptr<T> or std::weak_ptr<T> (also the libstdc++ bases).
bool isSharedOwnerType(QualType t) {
  const auto* rd = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  return rd != nullptr && sharedOwnerTemplate(rd->getSpecializedTemplate()->getQualifiedNameAsString());
}

// STN-88: libstdc++ declares operator*, operator->, get() and operator bool
// of std::shared_ptr in its bases, so clang converts the object to the base
// first. The base subobject is the owner itself: the object before the
// conversion, which paths and the side-effect rule know as for
// std::unique_ptr.
const Expr* sharedOwnerObject(const Expr* e) {
  if (e == nullptr) return e;
  const Expr* x = e->IgnoreParens();
  bool base = false;
  while (const auto* ic = dyn_cast<ImplicitCastExpr>(x)) {
    CastKind k = ic->getCastKind();
    if (k == CK_DerivedToBase || k == CK_UncheckedDerivedToBase) base = true;
    else if (k != CK_NoOp) break;
    x = ic->getSubExpr()->IgnoreParens();
  }
  return base && isSharedOwnerType(x->getType()) ? x : e;
}

// Den anropade (eller, före instansiering, någon kandidat i uppslagningen)
// bär en av annoteringarna.
bool calls(const CallExpr& c, std::initializer_list<Annotation> annotations) {
  auto annotated = [&](const FunctionDecl& fd) {
    return std::ranges::any_of(annotations, [&](Annotation a) { return hasAnnotation(fd, a); });
  };
  if (const FunctionDecl* fd = c.getDirectCallee()) return annotated(*fd);
  const auto* u = dyn_cast<UnresolvedLookupExpr>(c.getCallee()->IgnoreParenImpCasts());
  if (u == nullptr) return false;
  for (const NamedDecl* d : u->decls()) {
    d = d->getUnderlyingDecl();
    if (const auto* t = dyn_cast<FunctionTemplateDecl>(d)) d = t->getTemplatedDecl();
    if (const auto* fd = dyn_cast<FunctionDecl>(d); fd != nullptr && annotated(*fd)) return true;
  }
  return false;
}

const CallExpr* statementCall(const Stmt* s) {
  const auto* e = dyn_cast_or_null<Expr>(s);
  if (e == nullptr) return nullptr;
  e = e->IgnoreParens();
  if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr()->IgnoreParens();
  return dyn_cast<CallExpr>(e);
}
}  // namespace localcheck

bool isRequirementCall(const CallExpr& c) { return calls(c, {Annotation::depends, Annotation::dependsResult}); }

static std::vector<const CallExpr*> leadingContracts(const FunctionDecl& fd, bool exits) {
  std::vector<const CallExpr*> out;
  const auto* body = dyn_cast_or_null<CompoundStmt>(fd.getBody());
  if (body == nullptr) return out;
  const ASTContext& ctx = fd.getASTContext();
  // Kontraktsanropen känns igen också i ett mallmönster (olöst uppslagning).
  for (const Stmt* s : body->body()) {
    const CallExpr* c = statementCall(s);
    if (c != nullptr && isRequirementCall(*c)) {
      if (!exits) out.push_back(c);
      continue;
    }
    if (c != nullptr && calls(*c, {Annotation::throwsIf})) {
      if (exits) out.push_back(c);
      continue;
    }
    if ((c != nullptr && calls(*c, {Annotation::pre, Annotation::provedFor, Annotation::post, Annotation::unchanged})) ||
        assertMacro(s, ctx.getSourceManager(), ctx.getLangOpts()) ||
        disabledAssert(s, ctx.getSourceManager(), ctx.getLangOpts()) ||
        (fd.isTemplated() && wholeAssertExpansion(s, ctx.getSourceManager(), ctx.getLangOpts())))
      continue;
    break;
  }
  return out;
}

const FieldDecl* portAccessor(const FunctionDecl& fd) {
  const FunctionDecl* def = nullptr;
  if (!fd.hasBody(def) || def == nullptr) return nullptr;
  const auto* md = dyn_cast<CXXMethodDecl>(def);
  if (md == nullptr || md->isStatic() || md->isVirtual() || md->getAccess() != AS_private ||
      md->getParent()->isLambda() || isa<CXXConstructorDecl, CXXDestructorDecl, CXXConversionDecl>(md) ||
      md->isOverloadedOperator())
    return nullptr;
  const QualType ret = def->getReturnType();
  if (!ret->isLValueReferenceType() || ret->getPointeeType().isVolatileQualified()) return nullptr;
  const auto* body = dyn_cast_or_null<CompoundStmt>(def->getBody());
  if (body == nullptr || body->body_empty()) return nullptr;
  const auto* r = dyn_cast<ReturnStmt>(body->body_back());
  std::optional<PortElement> pe = r != nullptr ? portElement(r->getRetValue()) : std::nullopt;
  if (!pe || pe->field->getParent() != md->getParent()) return nullptr;
  const ASTContext& ctx = def->getASTContext();
  const QualType target = portArrayTarget(pe->field->getType());
  if (!ctx.hasSameUnqualifiedType(ret->getPointeeType(), target)) return nullptr;
  // Every expression it evaluates is free of side effects (no call, no
  // assignment, no ++ or --, as clang judges it): a call of it reads its
  // arguments and nothing else, so `unsigned i = change(v);` is no index.
  auto pure = [&](const Expr* e) { return e != nullptr && !e->HasSideEffects(ctx, /*IncludePossibleEffects=*/true); };
  if (!pure(pe->index())) return nullptr;
  for (const Stmt* s : body->body()) {
    if (s == r) break;
    if (const Expr* cond = preCondition(s)) {
      if (!pure(cond)) return nullptr;
      continue;
    }
    if (auto a = assertMacro(s, ctx.getSourceManager(), ctx.getLangOpts())) {
      if (!pure(a->condition)) return nullptr;
      continue;
    }
    if (disabledAssert(s, ctx.getSourceManager(), ctx.getLangOpts())) continue;  // not evaluated
    const auto* ds = dyn_cast<DeclStmt>(s);
    const auto* vd = ds != nullptr && ds->isSingleDecl() ? dyn_cast<VarDecl>(ds->getSingleDecl()) : nullptr;
    if (vd != nullptr && vd->isLocalVarDecl() && !vd->isStaticLocal() && vd->hasInit() &&
        vd->getType()->isIntegralOrEnumerationType() && !vd->getType()->isReferenceType() && pure(vd->getInit()))
      continue;
    return nullptr;
  }
  return pe->field;
}

const CXXMethodDecl* portAccessorCall(const Expr* e) {
  if (e == nullptr) return nullptr;
  const auto* call = dyn_cast<CXXMemberCallExpr>(e->IgnoreParenImpCasts());
  if (call == nullptr || !isa<CXXThisExpr>(call->getImplicitObjectArgument()->IgnoreParenImpCasts())) return nullptr;
  const CXXMethodDecl* m = call->getMethodDecl();
  return m != nullptr && portAccessor(*m) != nullptr ? m : nullptr;
}

namespace {
class RequirementFinder : public DynamicRecursiveASTVisitor {
 public:
  RequirementFinder() { ShouldVisitLambdaBody = true; ShouldVisitImplicitCode = true; }
  std::vector<const CallExpr*> found;
  std::vector<const CallExpr*> exits;
  bool VisitCallExpr(CallExpr* c) override {
    if (isRequirementCall(*c)) found.push_back(c);
    if (exceptionalExit(c)) exits.push_back(c);
    return true;
  }
  // En lokal klass är egna funktioner med egna krav (analyseras för sig).
  bool TraverseCXXRecordDecl(CXXRecordDecl* rd) override {
    return rd->isLambda() ? DynamicRecursiveASTVisitor::TraverseCXXRecordDecl(rd) : true;
  }
  // Ett defaultargument står utanför kroppen: varken funktionen som
  // deklarerar det eller anroparen som använder standardvärdet äger det
  // (ClangFactsSource rapporterar det där det står).
  bool TraverseCXXDefaultArgExpr(CXXDefaultArgExpr*) override { return true; }
  // Samma för en fältinitierare som en konstruktor använder (står vid fältet).
  bool TraverseCXXDefaultInitExpr(CXXDefaultInitExpr*) override { return true; }
  bool TraverseParmVarDecl(ParmVarDecl*) override { return true; }
};
}  // namespace

std::vector<const CallExpr*> leadingRequirements(const FunctionDecl& fd) {
  return leadingContracts(fd, false);
}

std::vector<const CallExpr*> allRequirements(const FunctionDecl& fd, bool* misplacedExit) {
  RequirementFinder finder;
  finder.TraverseDecl(const_cast<FunctionDecl*>(&fd));
  if (misplacedExit) *misplacedExit = false;
  if (misplacedExit && !finder.exits.empty()) {
    const auto leading = leadingContracts(fd, true);
    *misplacedExit = std::ranges::any_of(finder.exits, [&](const CallExpr* c) {
      return std::ranges::find(leading, c) == leading.end();
    });
  }
  return finder.found;
}

// PORK_PRE(c) när pork analyserar: ett anrop till pork::pre(bool).
static const Expr* leadingCondition(const Stmt* s, Annotation annotation) {
  const auto* e = dyn_cast_or_null<Expr>(s);
  if (e == nullptr) return nullptr;
  e = e->IgnoreParens();
  if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr()->IgnoreParens();
  const auto* c = dyn_cast<CallExpr>(e);
  if (c == nullptr || c->getNumArgs() != 1) return nullptr;
  const FunctionDecl* callee = c->getDirectCallee();
  if (callee == nullptr || !hasAnnotation(*callee, annotation)) return nullptr;
  return c->getArg(0);
}

const Expr* preCondition(const Stmt* s) { return leadingCondition(s, Annotation::pre); }

// Resolve aliases using the instantiated marker, never the macro spelling.
std::optional<ExceptionalExit> exceptionalExit(const Stmt* s) {
  const CallExpr* call = statementCall(s);
  if (!call || call->getNumArgs() != 1) return std::nullopt;
  const auto* fd = call->getDirectCallee();
  if (!fd || !hasAnnotation(*fd, Annotation::throwsIf)) return std::nullopt;
  const auto* args = fd->getTemplateSpecializationArgs();
  QualType type;
  if (args && args->size() == 1 && args->get(0).getKind() == TemplateArgument::Type)
    type = args->get(0).getAsType().getCanonicalType().getUnqualifiedType();
  return ExceptionalExit{type, call->getArg(0)};
}

const Expr* proofCondition(const Stmt* s) {
  const Expr* arg = leadingCondition(s, Annotation::provedFor);
  const auto* size = dyn_cast_or_null<UnaryExprOrTypeTraitExpr>(arg);
  if (size && size->getKind() == UETT_SizeOf && !size->isArgumentType())
    if (const Expr* bound = leadingCondition(size->getArgumentExpr(), Annotation::proofValue)) return bound;
  return arg;  // earlier annotation headers pass the condition directly
}

// PORK_POST(r, c) när pork analyserar: pork::post([&](R r) -> bool { return c; }).
std::optional<Postcondition> postCondition(const Stmt* s) {
  const auto* e = dyn_cast_or_null<Expr>(s);
  if (e == nullptr) return std::nullopt;
  e = e->IgnoreParens();
  if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr()->IgnoreParens();
  const auto* c = dyn_cast<CallExpr>(e);
  if (c == nullptr || c->getNumArgs() != 1) return std::nullopt;
  const FunctionDecl* callee = c->getDirectCallee();
  if (callee == nullptr || !hasAnnotation(*callee, Annotation::post)) return std::nullopt;
  const Expr* arg = c->getArg(0)->IgnoreImplicit();
  if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(arg)) arg = m->getSubExpr()->IgnoreImplicit();
  const auto* le = dyn_cast<LambdaExpr>(arg);
  if (le == nullptr) return std::nullopt;
  Postcondition post;
  post.lambda = le;
  post.at = c->getBeginLoc();
  const CXXMethodDecl* op = le->getCallOperator();
  if (op->getNumParams() == 1) post.result = op->getParamDecl(0);
  const auto* body = dyn_cast_or_null<CompoundStmt>(op->getBody());
  if (body != nullptr && body->size() == 1)
    if (const auto* r = dyn_cast<ReturnStmt>(body->body_front())) post.condition = r->getRetValue();
  return post;
}

// PORK_LOOP_INVARIANT(c) when pork analyses: pork::loop_invariant(c).
const Expr* loopInvariant(const Stmt* s) {
  const auto* e = dyn_cast_or_null<Expr>(s);
  if (e == nullptr) return nullptr;
  e = e->IgnoreParens();
  if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr()->IgnoreParens();
  const auto* c = dyn_cast<CallExpr>(e);
  if (c == nullptr || c->getNumArgs() != 1) return nullptr;
  const FunctionDecl* callee = c->getDirectCallee();
  if (callee == nullptr || !hasAnnotation(*callee, Annotation::loopInvariant)) return nullptr;
  return c->getArg(0);
}

// PORK_UNCHANGED(e) när pork analyserar: pork::unchanged(e).
const Expr* unchangedValue(const Stmt* s) {
  const auto* e = dyn_cast_or_null<Expr>(s);
  if (e == nullptr) return nullptr;
  e = e->IgnoreParens();
  if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr()->IgnoreParens();
  const auto* c = dyn_cast<CallExpr>(e);
  if (c == nullptr || c->getNumArgs() != 1) return nullptr;
  const FunctionDecl* callee = c->getDirectCallee();
  if (callee == nullptr || !hasAnnotation(*callee, Annotation::unchanged)) return nullptr;
  const Expr* arg = c->getArg(0)->IgnoreImplicit();
  if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(arg)) arg = m->getSubExpr()->IgnoreImplicit();
  return arg;
}

// PORK_OLD(e) när pork analyserar: pork::old(e), ett anrop som ger e:s värde.
const Expr* oldValue(const Expr* e) {
  const auto* c = e != nullptr ? dyn_cast<CallExpr>(e->IgnoreParenImpCasts()) : nullptr;
  if (c == nullptr || c->getNumArgs() != 1) return nullptr;
  const FunctionDecl* callee = c->getDirectCallee();
  if (callee == nullptr) return nullptr;
  if (!hasAnnotation(*callee, Annotation::old)) return nullptr;
  const Expr* arg = c->getArg(0)->IgnoreImplicit();
  if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(arg)) arg = m->getSubExpr()->IgnoreImplicit();
  return arg;
}

const Expr* activeArgument(const Expr* e) {
  const auto* c = e != nullptr ? dyn_cast<CallExpr>(e->IgnoreParenImpCasts()) : nullptr;
  if (c == nullptr || c->getNumArgs() == 0) return nullptr;
  const FunctionDecl* callee = c->getDirectCallee();
  if (callee == nullptr || !hasAnnotation(*callee, Annotation::active)) return nullptr;
  // C: pork_detail_active(0, (u.m)).
  return c->getArg(c->getNumArgs() - 1)->IgnoreParenImpCasts();
}

// Namnet som matchas mot trust-listan: kvalificerat, utan templateargument.
// Medlemmar i en klasstemplate-instans får mallens namn:
// std::optional<int>::has_value -> "std::optional::has_value".
// En C-funktion i det globala namnrummet (glibc:s ::sqrt) som std exporterar
// med en using-deklaration (`namespace std { using ::sqrt; }` i <cmath>).
static bool reexportedByStd(const FunctionDecl& fd) {
  if (!fd.getDeclContext()->getRedeclContext()->isTranslationUnit() || fd.getDeclName().isEmpty()) return false;
  ASTContext& ctx = fd.getASTContext();
  if (pork::library::projectDeclaration(fd)) return false;
  for (const NamedDecl* d : lookupName(*ctx.getTranslationUnitDecl(), "std")) {
    const auto* ns = dyn_cast<NamespaceDecl>(d);
    if (ns == nullptr) continue;
    for (const NamedDecl* m : ns->getPrimaryContext()->lookup(fd.getDeclName()))
      if (const auto* shadow = dyn_cast<UsingShadowDecl>(m);
          shadow != nullptr && shadow->getTargetDecl()->getCanonicalDecl() == fd.getCanonicalDecl())
        return true;
  }
  return false;
}

namespace localcheck {
// En std::ranges-algoritm heter som objektet, i typens namnrymd:
// `std::ranges::__find_if_fn::operator()` -> "std::ranges::find_if".
std::string niebloidName(const FunctionDecl& fd) {
  std::string algorithm = niebloid(fd);
  if (algorithm.empty()) return {};
  const auto* ns = dyn_cast<NamespaceDecl>(cast<CXXMethodDecl>(fd).getParent()->getDeclContext()->getRedeclContext());
  // En CPO (std::ranges::__access::_Size) heter som objektet i std::ranges.
  if (ns != nullptr && ns->getName().starts_with("__"))
    ns = dyn_cast<NamespaceDecl>(ns->getDeclContext()->getRedeclContext());
  return ns != nullptr ? ns->getQualifiedNameAsString() + "::" + algorithm : std::string();
}
}  // namespace localcheck

// std::variant's converting constructor and assignment ([variant.ctor]/14,
// [variant.assign]) copy-initialise the chosen alternative: an owner whose
// constructor from a raw pointer is explicit (std::unique_ptr,
// std::shared_ptr) is never chosen for a pointer argument. Not the
// in_place forms or emplace, which direct-initialise.
namespace localcheck {
bool variantConversion(const FunctionDecl& fd) {
  const auto* md = dyn_cast<CXXMethodDecl>(&fd);
  if (md == nullptr) return false;
  const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(md->getParent());
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::variant") return false;
  if (const auto* ctor = dyn_cast<CXXConstructorDecl>(md)) {
    if (ctor->getNumParams() == 0) return false;
    const CXXRecordDecl* tag = ctor->getParamDecl(0)->getType().getNonReferenceType()->getAsCXXRecordDecl();
    return tag == nullptr || !tag->getName().starts_with("in_place");
  }
  return md->getOverloadedOperator() == OO_Equal;
}
}  // namespace localcheck

// A pointer argument of a non-template member function of a std container
// whose parameter is itself a pointer (`m[&ship]`, `m.find(p)`, `s.erase(p)`
// with a key `const T*`): the container stores or compares the pointer as
// a pointer; it builds no owner from it. Member templates (emplace,
// try_emplace, insert(P&&)) may, and stay origins.
namespace localcheck {
bool keptAsPointer(const FunctionDecl& fd, unsigned param) {
  const auto* md = dyn_cast<CXXMethodDecl>(&fd);
  if (md == nullptr || fd.getPrimaryTemplate() != nullptr || fd.getDescribedFunctionTemplate() != nullptr ||
      param >= fd.getNumParams())
    return false;
  const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(md->getParent());
  if (spec == nullptr) return false;
  static const std::set<std::string> containers = {
      "std::map",          "std::multimap",     "std::set",       "std::multiset", "std::unordered_map",
      "std::unordered_multimap", "std::unordered_set", "std::unordered_multiset", "std::vector",
      "std::deque",        "std::list",         "std::forward_list"};
  if (!containers.contains(spec->getSpecializedTemplate()->getQualifiedNameAsString())) return false;
  return fd.getParamDecl(param)->getType().getNonReferenceType()->isPointerType();
}
}  // namespace localcheck

// The qualified name of a template nested in a class template specialization
// carries the enclosing class's arguments (`std::_Flat_map_impl<int, ...>::
// _Iterator`); trust lists name it without them (`std::_Flat_map_impl::_Iterator`).
namespace localcheck {
std::string withoutTemplateArgs(const std::string& qn) {
  std::string out;
  int depth = 0;
  for (char c : qn) {
    if (c == '<') ++depth;
    else if (c == '>' && depth > 0) --depth;
    else if (depth == 0) out += c;
  }
  return out;
}
}  // namespace localcheck

// STN-174: several filesystem bitmask types share operator&. Select the
// library's by-value perms overload before looking up its trust entry.
static bool permissionIntersection(const FunctionDecl& fd) {
  if (fd.getOverloadedOperator() != OO_Amp || fd.getNumParams() != 2 ||
      fd.getQualifiedNameAsString() != "std::filesystem::operator&" || !library::systemDeclaration(fd))
    return false;
  QualType result = fd.getReturnType().getCanonicalType();
  const auto* type = result->getAs<EnumType>();
  return type && type->getDecl()->getQualifiedNameAsString() == "std::filesystem::perms" &&
         library::systemDeclaration(*type->getDecl()) &&
         fd.getParamDecl(0)->getType().getCanonicalType() == result &&
         fd.getParamDecl(1)->getType().getCanonicalType() == result;
}

std::string trustAlias(const FunctionDecl& fd) {
  // Keep explicit trust files naming the overload set working.
  if (permissionIntersection(fd)) return fd.getQualifiedNameAsString();
  if (std::string key = library::dataTrustKey(fd); !key.empty()) return key;
  // std::ranges::data and cdata run r.data(): trusted only on a std class
  // whose data() is const (constDataClass), as std::data.
  if (std::string n = niebloidName(fd); (n == "std::ranges::data" || n == "std::ranges::cdata") &&
                                        fd.getNumParams() == 1 && library::constDataClass(fd.getParamDecl(0)->getType()))
    return "view:" + n;
  if (!niebloidName(fd).empty()) return fd.getQualifiedNameAsString();
  return reexportedByStd(fd) ? fd.getQualifiedNameAsString() : std::string();
}

namespace localcheck {
// STN-182: `__builtin_expect(e, c)` gives e; the compiler defines it, and
// the arguments are checked as any expression.
bool conditionHint(const FunctionDecl& f) {
  unsigned id = f.getBuiltinID();
  return id == Builtin::BI__builtin_expect || id == Builtin::BI__builtin_expect_with_probability;
}
}  // namespace localcheck

// a class nested in a std class template (`iota_view<int, int>::
// _Iterator`, `transform_view<V, F>::_Iterator<true>`) is named by the
// templates without their arguments (`std::ranges::iota_view::_Iterator`),
// so one trust line covers every instance. Empty for other classes.
std::string nestedStdClassName(const CXXRecordDecl& rd) {
  std::vector<const CXXRecordDecl*> chain;
  for (const DeclContext* dc = &rd; const auto* r = dyn_cast<CXXRecordDecl>(dc); dc = r->getDeclContext())
    chain.push_back(r);
  if (chain.size() < 2 || !library::inStdNamespace(*chain.back())) return {};
  bool templated = false;
  for (const CXXRecordDecl* r : chain) templated = templated || isa<ClassTemplateSpecializationDecl>(r);
  if (!templated) return {};
  auto nameOf = [](const CXXRecordDecl* r, bool qualified) {
    if (const auto* s = dyn_cast<ClassTemplateSpecializationDecl>(r))
      return qualified ? s->getSpecializedTemplate()->getQualifiedNameAsString()
                       : s->getSpecializedTemplate()->getNameAsString();
    return qualified ? r->getQualifiedNameAsString() : r->getNameAsString();
  };
  std::string n = nameOf(chain.back(), true);
  for (auto it = chain.rbegin() + 1; it != chain.rend(); ++it) n += "::" + nameOf(*it, false);
  return n;
}

std::string trustName(const FunctionDecl& fd) {
  if (permissionIntersection(fd)) return "std::filesystem::operator&(perms,perms)";
  if (std::string n = niebloidName(fd); !n.empty()) return n;
  if (reexportedByStd(fd)) return "std::" + fd.getNameAsString();
  if (const auto* md = dyn_cast<CXXMethodDecl>(&fd)) {
    if (std::string cls = nestedStdClassName(*md->getParent()); !cls.empty()) {
      std::string last = cls.substr(cls.rfind("::") + 2);
      std::string member = isa<CXXConstructorDecl>(md)  ? last
                           : isa<CXXDestructorDecl>(md) ? "~" + last
                                                        : md->getNameAsString();
      return cls + "::" + member;
    }
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(md->getParent())) {
      const ClassTemplateDecl* tmpl = spec->getSpecializedTemplate();
      std::string member = isa<CXXConstructorDecl>(md)  ? tmpl->getNameAsString()
                           : isa<CXXDestructorDecl>(md) ? "~" + tmpl->getNameAsString()
                                                        : md->getNameAsString();
      // std::numeric_limits: the trust line without arguments covers the
      // specializations the standard gives, for built-in arithmetic types.
      // For another T the name keeps the argument, so a line must name it.
      if (tmpl->getQualifiedNameAsString() == "std::numeric_limits" && spec->getTemplateArgs().size() == 1 &&
          spec->getTemplateArgs()[0].getKind() == TemplateArgument::Type) {
        QualType t = spec->getTemplateArgs()[0].getAsType().getCanonicalType().getUnqualifiedType();
        if (!isa<BuiltinType>(t) || !(t->isIntegerType() || t->isRealFloatingType()))
          return "std::numeric_limits<" + t.getAsString(fd.getASTContext().getPrintingPolicy()) + ">::" + member;
      }
      return tmpl->getQualifiedNameAsString() + "::" + member;
    }
  }
  return fd.getQualifiedNameAsString();
}

// Klassen i den korta formen av antagandena: `tmpl` ("std::basic_string"),
// eller standardens alias när specialiseringen har en teckentyp och bara
// standardargument efter den (`std::basic_string<char>` -> "std::string").
namespace localcheck {
std::string assumptionClass(const CXXRecordDecl& rd, const std::string& tmpl) {
  const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&rd);
  if (spec == nullptr) return tmpl;
  llvm::ArrayRef<TemplateArgument> args = spec->getTemplateArgs().asArray();
  if (args.empty() || args[0].getKind() != TemplateArgument::Type) return tmpl;
  QualType ch = args[0].getAsType().getCanonicalType();
  if (!ch->isAnyCharacterType() || ch.hasQualifiers()) return tmpl;
  for (const TemplateArgument& a : args.drop_front()) {
    // std::char_traits<C>, std::allocator<C>, std::regex_traits<C>
    if (a.getKind() != TemplateArgument::Type) return tmpl;
    const auto* d =
        dyn_cast_or_null<ClassTemplateSpecializationDecl>(a.getAsType().getCanonicalType()->getAsCXXRecordDecl());
    if (d == nullptr) return tmpl;
    std::string n = d->getSpecializedTemplate()->getQualifiedNameAsString();
    if (n != "std::char_traits" && n != "std::allocator" && n != "std::regex_traits") return tmpl;
    llvm::ArrayRef<TemplateArgument> inner = d->getTemplateArgs().asArray();
    if (inner.size() != 1 || inner[0].getKind() != TemplateArgument::Type ||
        inner[0].getAsType().getCanonicalType() != ch)
      return tmpl;
  }
  std::string alias = pork::standardAlias(tmpl, ch.getAsString());
  return alias.empty() ? tmpl : alias;
}
// En medlem i en klass i en systemheader: klassen (assumptionClass), annars
// tomt. Niebloider (`std::ranges::find_if`, operator() i __find_if_fn) är
// fria funktioner.
std::string assumptionGroup(const FunctionDecl& fd) {
  const auto* md = dyn_cast<CXXMethodDecl>(&fd);
  if (md == nullptr || pork::library::projectDeclaration(fd)) return "";
  std::string name = trustName(fd);
  std::size_t colon = name.rfind("::");
  if (colon == std::string::npos) return "";
  std::string cls = name.substr(0, colon);
  std::size_t before = cls.rfind("::");
  if (cls.substr(before == std::string::npos ? 0 : before + 2) != md->getParent()->getName()) return "";
  return assumptionClass(*md->getParent(), cls);
}
}  // namespace localcheck

// Kvalificerat namn med templateargument, t.ex. "Box<Holder>".
std::string recordName(const CXXRecordDecl& rd) {
  std::string out;
  llvm::raw_string_ostream os(out);
  rd.getNameForDiagnostic(os, rd.getASTContext().getPrintingPolicy(), /*Qualified=*/true);
  return out;
}

namespace localcheck {

// STN-73: en icke-const metod i C som returnerar C& (operator=, +=). I
// Stone får den bara returnera *this, så anroparen vet att resultatet är
// objektet. Inte för betrodd kod och std, vars kropp inte granskas här.
bool returnsThis(const FunctionDecl& fd) {
  const auto* md = dyn_cast<CXXMethodDecl>(&fd);
  if (md == nullptr || !objectMember(md) || md->isConst() || isa<CXXConstructorDecl>(md)) return false;
  const auto* ref = md->getReturnType()->getAs<LValueReferenceType>();
  if (ref == nullptr || ref->getPointeeType().isConstQualified() || ref->getPointeeType().isVolatileQualified())
    return false;
  const ASTContext& ctx = md->getASTContext();
  return ctx.hasSameType(ref->getPointeeType().getCanonicalType(),
                         ctx.getCanonicalTagType(md->getParent()));
}

// A member function with an object (not static, not a lambda's call operator
// standing for a free function).
static bool isInstanceMethod(const FunctionDecl& fd) {
  const auto* md = dyn_cast<CXXMethodDecl>(&fd);
  return md != nullptr && objectMember(md);
}

// STN-76: en icke-const metod som returnerar T& (T inte klassen själv,
// int& operator[]). Den får bara returnera en väg in i *this.
bool returnsMemberRef(const FunctionDecl& fd) {
  const auto* md = dyn_cast<CXXMethodDecl>(&fd);
  if (md == nullptr || !objectMember(md) || md->isConst() || isa<CXXConstructorDecl>(md) || returnsThis(fd))
    return false;
  if (md->getRefQualifier() == RQ_RValue) return false;
  const auto* ref = md->getReturnType()->getAs<LValueReferenceType>();
  return ref != nullptr && !ref->getPointeeType().isConstQualified() && !ref->getPointeeType().isVolatileQualified();
}

bool returnsMemberRefChecked(const FunctionDecl& fd) {
  return returnsMemberRef(fd) && pork::library::projectDeclaration(fd) &&
         !hasAnnotation(fd, Annotation::trusted);
}

// STN-10: a function of the program that is not a member function of an
// object and returns `T&` (not const) to a value type, with writable
// reference parameters and no writable pointer parameter: their indices.
// The result points into one of them. A call of it is a path to each of
// those arguments, written when the result is written (as STN-76).
std::vector<unsigned> returnsParamsRefChecked(const FunctionDecl& fd) {
  if (isInstanceMethod(fd) || pork::library::systemDeclaration(fd) ||
      hasAnnotation(fd, Annotation::trusted))
    return {};
  const auto* ref = fd.getReturnType()->getAs<LValueReferenceType>();
  if (ref == nullptr || ref->getPointeeType().isConstQualified() || ref->getPointeeType().isVolatileQualified())
    return {};
  std::vector<unsigned> out;
  for (const ParmVarDecl* p : fd.parameters()) {
    QualType t = p->getType();
    bool writable = (t->isLValueReferenceType() || t->isPointerType()) && !t->getPointeeType().isConstQualified();
    if (!writable) continue;
    if (t->isPointerType()) return {};
    out.push_back(p->getFunctionScopeIndex());
  }
  return out;
}

// The same with exactly one such parameter (`int& first(std::vector<int>& v)`):
// its index. A call of it is a path to that whole argument.
std::optional<unsigned> returnsParamRefChecked(const FunctionDecl& fd) {
  std::vector<unsigned> all = returnsParamsRefChecked(fd);
  if (all.size() != 1) return std::nullopt;
  return all.front();
}

// STN-10: en egen const-metod som returnerar const T& och inte har några
// referensparametrar: resultatet kan bara peka in i *this.
bool returnsConstRefIntoThis(const FunctionDecl& fd) {
  const auto* md = dyn_cast<CXXMethodDecl>(&fd);
  if (md == nullptr || !objectMember(md) || !md->isConst()) return false;
  const auto* ref = md->getReturnType()->getAs<LValueReferenceType>();
  if (ref == nullptr || !ref->getPointeeType().isConstQualified()) return false;
  for (const ParmVarDecl* p : md->parameters())
    if (p->getType()->isReferenceType() || p->getType()->isPointerType()) return false;
  return pork::library::projectDeclaration(fd) &&
         !hasAnnotation(fd, Annotation::trusted);
}

// STN-10: a function of the program, defined here, that is not a member
// function of an object and returns `const T&`, with no pointer parameter.
// Its own returns are paths into its reference parameters (checked by this
// rule), so `return f(...)` borrows one of the arguments; the loan model
// decides which, and whether it outlives the caller.
bool returnsConstRefOfProgram(const FunctionDecl& fd) {
  if (isInstanceMethod(fd) || pork::library::systemDeclaration(fd) ||
      hasAnnotation(fd, Annotation::trusted) || !fd.isDefined())
    return false;
  const auto* ref = fd.getReturnType()->getAs<LValueReferenceType>();
  if (ref == nullptr || !ref->getPointeeType().isConstQualified() || ref->getPointeeType().isVolatileQualified())
    return false;
  for (const ParmVarDecl* p : fd.parameters())
    if (p->getType()->isPointerType()) return false;
  return true;
}

bool returnsThisChecked(const FunctionDecl& fd) {
  return returnsThis(fd) && pork::library::projectDeclaration(fd) &&
         !hasAnnotation(fd, Annotation::trusted);
}

std::vector<Subobject> subobjects(const CXXRecordDecl& decl) {
  std::vector<Subobject> out;
  const CXXRecordDecl* rd = decl.getDefinition();
  if (rd == nullptr) return out;
  for (const CXXBaseSpecifier& b : rd->bases()) out.push_back({&b, nullptr});
  for (const FieldDecl* f : rd->fields())
    if (!f->isUnnamedBitField()) out.push_back({nullptr, f});  // LocalCheck 6: `int : 5;` kan inte initieras
  return out;
}

// Har typen (eller någon av dess baser) fält?
bool hasFields(QualType t) {
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return true;
  for (const Subobject& o : subobjects(*rd))
    if (o.field != nullptr || hasFields(o.type())) return true;
  return false;
}

// En bas med fält som förekommer mer än en gång bland delobjekten.
std::optional<std::string> repeatedBase(const CXXRecordDecl& rd) {
  std::map<const Type*, int> seen;
  std::optional<std::string> found;
  auto walk = [&](auto& self, const CXXRecordDecl& r) -> void {
    for (const CXXBaseSpecifier& b : r.bases()) {
      const CXXRecordDecl* base = b.getType()->getAsCXXRecordDecl();
      if (base == nullptr || !base->hasDefinition()) continue;
      const Type* key = b.getType()->getCanonicalTypeUnqualified().getTypePtr();
      if (++seen[key] == 2 && !found && hasFields(b.getType())) found = base->getQualifiedNameAsString();
      self(self, *base->getDefinition());
    }
  };
  walk(walk, rd);
  return found;
}

const Expr* stripNoOp(const Expr* e) {
  while (true) {
    e = e->IgnoreParens();
    const auto* ice = dyn_cast<ImplicitCastExpr>(e);
    if (ice == nullptr || ice->getCastKind() != CK_NoOp) return e;
    e = ice->getSubExpr();
  }
}

// En temporär, även i ett standardargument (`comp = {}` i std::ranges::sort):
// det utvärderas på nytt vid varje anrop.
bool isTemporary(const Expr* e) {
  e = stripNoOp(e);
  if (const auto* d = dyn_cast<CXXDefaultArgExpr>(e)) e = stripNoOp(d->getExpr());
  return isa<MaterializeTemporaryExpr>(e);
}

// STN-73: `Builder{}.width(3)` with `Builder& width(int)` returning *this:
// the result is the temporary itself (also along a chain,
// `Builder{}.width(3).height(4)`).
bool isTemporaryThroughThis(const Expr* e) {
  e = stripNoOp(e);
  const auto* call = dyn_cast<CallExpr>(e);
  if (call == nullptr) return false;
  const FunctionDecl* f = call->getDirectCallee();
  const Expr* object = nullptr;
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(call)) object = mc->getImplicitObjectArgument();
  else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(call); oc != nullptr && oc->getNumArgs() > 0 &&
           isa_and_nonnull<CXXMethodDecl>(f))
    object = oc->getArg(0);
  if (f == nullptr || object == nullptr || !returnsThisChecked(*f)) return false;
  return isTemporary(object) || isTemporaryThroughThis(object);
}

}  // namespace localcheck

namespace {

}  // namespace

bool isInterfaceContract(const FunctionDecl& fd) { return hasAnnotation(fd, Annotation::interfaceContract); }

const CXXMethodDecl* contractedMethod(const FunctionDecl& fd, std::string* why) {
  auto no = [&](std::string w) -> const CXXMethodDecl* {
    if (why) *why = std::move(w);
    return nullptr;
  };
  if (isa<CXXMethodDecl>(fd)) return no("an interface contract must be a free function");
  if (fd.getNumParams() == 0) return no("the first parameter of an interface contract must be the interface");
  const auto* ref = fd.getParamDecl(0)->getType()->getAs<LValueReferenceType>();
  const CXXRecordDecl* rd = ref ? ref->getPointeeType()->getAsCXXRecordDecl() : nullptr;
  if (rd == nullptr || !rd->hasDefinition() || !rd->getDefinition()->isPolymorphic())
    return no("the first parameter of an interface contract must be the interface");
  bool selfConst = ref->getPointeeType().isConstQualified();
  const ASTContext& ctx = fd.getASTContext();
  for (const CXXMethodDecl* m : rd->getDefinition()->methods()) {
    if (m->getDeclName() != fd.getDeclName() || !m->isVirtual() || m->isStatic()) continue;
    if (m->getNumParams() + 1 != fd.getNumParams() || m->isConst() != selfConst) continue;
    if (!ctx.hasSameType(m->getReturnType(), fd.getReturnType())) continue;
    bool same = true;
    for (unsigned i = 0; i < m->getNumParams() && same; ++i)
      same = ctx.hasSameType(m->getParamDecl(i)->getType(), fd.getParamDecl(i + 1)->getType());
    if (same) return m;
  }
  return no("no virtual method '" + recordName(*rd->getDefinition()) + "::" + fd.getNameAsString() +
            "' with this signature (const I& self for a const method)");
}

void classShape(const CXXMethodDecl& md, const TrustList& trust, FunctionFacts& f) {
  Assumptions ignored;
  TypeRules types(md.getASTContext(), trust, ignored);
  const CXXRecordDecl* rd = md.getParent()->getDefinition();
  if (rd == nullptr) return;
  std::vector<const CXXRecordDecl*> todo{rd};
  while (!todo.empty()) {
    const CXXRecordDecl* r = todo.back();
    todo.pop_back();
    for (const CXXBaseSpecifier& b : r->bases())
      if (const CXXRecordDecl* base = b.getType()->getAsCXXRecordDecl(); base && base->hasDefinition())
        todo.push_back(base->getDefinition());
    for (const FieldDecl* fd : r->fields())
      if (!fd->getType()->isReferenceType()) types.reachSet(fd->getType(), f.fieldReach);
  }
  QualType self = md.getASTContext().getCanonicalTagType(rd);
  for (const TypeRules::HiddenRef& h : types.hiddenRefs(self)) {
    RefShape r{recordName(*cast<CXXRecordDecl>(h.field->getParent())) + "::" + h.field->getNameAsString(),
               TypeRules::typeKey(h.type), {}, h.isConst};
    types.reachSet(h.type, r.reach);
    f.contextRefs.push_back(std::move(r));
  }
  f.hasPorts = types.reachesPort(self, true);
  f.constMethod = md.isConst();
}

// STN-167 (HJ3, granskning 2026-12-04): en pekare med en std-behållares
// iteratortyp får aritmetik (STN-39), så den får bara sitt värde från ett
// uttryck med samma slags typ (begin()/end(), en annan iterator, it + n),
// aldrig från `&x` eller data(): stavningen ensam gör inte en pekare till en
// position i en behållare.
// An explicit cast (static_cast, functional or C cast) and a braced
// initializer are judged by their operand, as an assignment is: writing the
// iterator type in a cast does not make `&x` a position either.
// A cast between pointers whose pointee types are not similar ([conv.qual]),
// derived to base above all, leaves a pointer that may not be stepped
// ([expr.add]/6): `std::array<B, 4>::iterator q = a.begin()` over D.
// Sets `retyped` to the two pointee types.
bool changesPointee(const CastExpr& c, ASTContext& ctx, std::string* retyped) {
  QualType to = c.getType(), from = c.getSubExpr()->getType();
  if (!to->isPointerType() || !from->isPointerType()) return false;
  if (ctx.hasSimilarType(to->getPointeeType(), from->getPointeeType())) return false;
  if (retyped != nullptr)
    *retyped = from->getPointeeType().getCanonicalType().getUnqualifiedType().getAsString() + " to " +
               to->getPointeeType().getCanonicalType().getUnqualifiedType().getAsString();
  return true;
}

bool iteratorOrigin(const Expr* e, ASTContext& ctx, std::string* retyped = nullptr) {
  e = e->IgnoreParens();
  while (const auto* c = dyn_cast<ImplicitCastExpr>(e)) {
    if (changesPointee(*c, ctx, retyped)) return false;
    if (c->getCastKind() != CK_NoOp && c->getCastKind() != CK_LValueToRValue) break;
    e = c->getSubExpr()->IgnoreParens();
  }
  if (const auto* c = dyn_cast<ExplicitCastExpr>(e))
    return !changesPointee(*c, ctx, retyped) && iteratorOrigin(c->getSubExpr(), ctx, retyped);
  if (const auto* il = dyn_cast<InitListExpr>(e)) {
    if (il->getNumInits() == 0) return true;  // value-initialized: null
    if (il->getNumInits() == 1) return iteratorOrigin(il->getInit(0), ctx, retyped);
  }
  if (e->isNullPointerConstant(ctx, Expr::NPC_ValueDependentIsNotNull)) return true;
  if (const auto* c = dyn_cast<AbstractConditionalOperator>(e))
    return iteratorOrigin(c->getTrueExpr(), ctx, retyped) && iteratorOrigin(c->getFalseExpr(), ctx, retyped);
  // std::next(it, n) and std::prev(it, n), also the std::ranges objects,
  // return a copy of it stepped ([iterator.operations],
  // [range.iter.op.next]): the same kind of position as it, as `it + n`,
  // although the deduced return type names the pointer.
  if (auto step = library::iteratorStep(e); step && e->getType()->isPointerType())
    return iteratorOrigin(step->base, ctx, retyped);
  return isStdIteratorPointer(e->getType());
}

class IteratorOrigins : public DynamicRecursiveASTVisitor {
 public:
  IteratorOrigins(ASTContext& ctx, QualType ret) : ctx_(ctx), ret_(ret) { ShouldVisitImplicitCode = true; }
  Reason reason;
  bool VisitVarDecl(VarDecl* v) override {
    if (v->hasInit() && isStdIteratorPointer(v->getType()) && !isa<ParmVarDecl>(v)) check(v->getInit());
    return true;
  }
  bool VisitBinaryOperator(BinaryOperator* b) override {
    if (b->getOpcode() == BO_Assign && isStdIteratorPointer(b->getLHS()->getType())) check(b->getRHS());
    return true;
  }
  // A cast to an iterator type that is used without a variable:
  // `*(static_cast<It>(&x) + 2)`.
  bool VisitExplicitCastExpr(ExplicitCastExpr* c) override {
    if (isStdIteratorPointer(c->getType())) check(c);
    return true;
  }
  bool VisitReturnStmt(ReturnStmt* r) override {
    if (r->getRetValue() != nullptr && isStdIteratorPointer(ret_)) check(r->getRetValue());
    return true;
  }
  bool VisitCallExpr(CallExpr* c) override {
    const FunctionDecl* f = c->getDirectCallee();
    if (f == nullptr) return true;
    unsigned shift = objectBeforeParameters(c, f) ? 1 : 0;
    for (unsigned i = 0; i + shift < c->getNumArgs() && i < f->getNumParams(); ++i)
      if (isStdIteratorPointer(f->getParamDecl(i)->getType())) check(c->getArg(i + shift));
    return true;
  }
  bool VisitCXXConstructExpr(CXXConstructExpr* c) override {
    const CXXConstructorDecl* f = c->getConstructor();
    for (unsigned i = 0; i < c->getNumArgs() && i < f->getNumParams(); ++i)
      if (isStdIteratorPointer(f->getParamDecl(i)->getType())) check(c->getArg(i));
    return true;
  }

 private:
  void check(const Expr* e) {
    std::string retyped;
    if (reason || iteratorOrigin(e, ctx_, &retyped)) return;
    if (!retyped.empty()) {
      reason = "an iterator's pointer is converted from " + retyped + " (pointer arithmetic needs the element type)";
      return;
    }
    reason = "a pointer that is not a container's iterator becomes one (pointer arithmetic): " +
             e->getType().getAsString();
  }
  ASTContext& ctx_;
  QualType ret_;
};

// P-b i docs/stone_model.md: G1 ur CFG:n. Varje element i funktionens CFG som
// kör kod (anrop, konstruktion, implicit och temporär destruktor,
// initierare) når viss användarkod (UserCodeScan, STN-67). Den ska finnas
// bland de anrop som analysen redovisat (callees). Annars har en regel
// släppt igenom kod som körs utan att den granskats: not-stone, i stället
// för ett tyst hål. Undantag (kod som inte körs eller granskas på plats):
// consteval-funktioner, pork:s kontraktsfunktioner och lambdakroppar
// (UserCodeScan följer dem inte, STN-40).
// STN-171 del 3 ([filebuf]/2, C 7.21.5.3/7): i en std::fstream eller en
// std::iostream&-parameter får en läsning inte följa direkt på en skrivning
// utan flush(), seekg eller seekp emellan, och en skrivning inte direkt på
// en läsning utan en sökning. Per ström och väg: mängden av möjliga
// senaste riktningar (R, W), förenad där vägar möts. En parameter börjar
// okänd (båda). En std::stringstream har ingen riktning.
Reason streamDirections(const FunctionDecl& fd) {
  if (!fd.hasBody()) return std::nullopt;
  enum : unsigned { R = 1, W = 2, U = 4 };  // U: anroparens senaste riktning, okänd
  using Dirs = std::map<const ValueDecl*, unsigned>;
  Dirs entry;
  for (const ParmVarDecl* p : fd.parameters())
    if (isIOStreamRef(p->getType())) entry[p] = U;
  auto tracked = [](const Expr* e) -> const ValueDecl* {
    const auto* dr = e != nullptr ? dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts()) : nullptr;
    if (dr == nullptr) return nullptr;
    if (const auto* p = dyn_cast<ParmVarDecl>(dr->getDecl())) return isIOStreamRef(p->getType()) ? p : nullptr;
    const auto* v = dyn_cast<VarDecl>(dr->getDecl());
    return v != nullptr && v->hasLocalStorage() && localStreamType(v->getType()) == "std::fstream" ? v : nullptr;
  };
  bool hasAny = !entry.empty();
  if (!hasAny) {
    struct Find : DynamicRecursiveASTVisitor {
      bool found = false;
      bool VisitVarDecl(VarDecl* v) override {
        if (v->hasLocalStorage() && localStreamType(v->getType()) == "std::fstream") found = true;
        return true;
      }
    } find;
    find.TraverseStmt(fd.getBody());
    if (!find.found) return std::nullopt;
  }
  ASTContext& ctx = fd.getASTContext();
  AnalysisDeclContextManager mgr(ctx);
  mgr.getCFGBuildOptions().setAllAlwaysAdd();
  AnalysisDeclContext* ac = mgr.getContext(&fd);
  CFG* cfg = ac != nullptr ? ac->getCFG() : nullptr;
  if (cfg == nullptr) return std::string("STN-171: cannot build the control-flow graph to follow the stream directions");
  prepareCfg(*cfg);
  const TryPaths tries = tryPaths(*cfg);
  auto line = [&](const Stmt* st) {
    return std::to_string(ctx.getSourceManager().getSpellingLineNumber(st->getBeginLoc()));
  };
  // Ett element: vad det gör med vilken ström.
  enum class Op { none, read, write, seek, flush };
  auto opOf = [&](const Stmt* st, const ValueDecl*& v) -> Op {
    v = nullptr;
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(st); oc != nullptr && oc->getNumArgs() == 2 &&
                                                            oc->getDirectCallee() != nullptr &&
                                                            inSystem(*oc->getDirectCallee())) {
      if (oc->getOperator() == OO_LessLess && (v = tracked(streamChainRoot(oc->getArg(0))))) return Op::write;
      if (oc->getOperator() == OO_GreaterGreater && (v = tracked(streamChainRoot(oc->getArg(0))))) return Op::read;
    }
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(st); mc != nullptr && mc->getMethodDecl() != nullptr) {
      if ((v = tracked(mc->getImplicitObjectArgument())) == nullptr) return Op::none;
      std::string n = mc->getMethodDecl()->getNameAsString();
      if (n == "seekg" || n == "seekp" || n == "close") return Op::seek;
      if (n == "flush") return Op::flush;
      if (n == "rdbuf") return Op::read;  // `out << f.rdbuf()` (2b)
      return Op::none;
    }
    if (const auto* call = dyn_cast<CallExpr>(st); call != nullptr && !isa<CXXOperatorCallExpr>(call)) {
      const FunctionDecl* f = call->getDirectCallee();
      if (f != nullptr && inSystem(*f) && f->getQualifiedNameAsString() == "std::getline" && call->getNumArgs() >= 2 &&
          (v = tracked(call->getArg(0))))
        return Op::read;
      // Ett argument till en std::ostream&-parameter i egen kod (STN-170):
      // skrivning. Andra argument (PORK_DEPENDS) gör inget med strömmen.
      for (unsigned i = 0; f != nullptr && i < call->getNumArgs() && i < f->getNumParams(); ++i)
        if (isOutputStreamRef(f->getParamDecl(i)->getType()) && (v = tracked(call->getArg(i)))) return Op::write;
      v = nullptr;
    }
    if (const auto* ds = dyn_cast<DeclStmt>(st))
      for (const Decl* d : ds->decls())
        if (const auto* vd = dyn_cast<VarDecl>(d); vd != nullptr && vd->hasLocalStorage() &&
                                                    localStreamType(vd->getType()) == "std::fstream") {
          v = vd;
          return Op::seek;  // nyöppnad: ingen riktning än
        }
    return Op::none;
  };
  std::map<unsigned, Dirs> in;  // blockets id -> riktningar vid ingången
  in[cfg->getEntry().getBlockID()] = entry;
  std::vector<const CFGBlock*> work{&cfg->getEntry()};
  std::set<unsigned> queued{cfg->getEntry().getBlockID()};
  // Riktningarna d flödar till block sb (första besöket eller nya bitar).
  auto flow = [&](const Dirs& d, const CFGBlock* sb) {
    bool changed = !in.contains(sb->getBlockID());  // första besöket
    Dirs& target = in[sb->getBlockID()];
    for (const auto& [var, bits] : d) {
      unsigned& t = target[var];
      if ((t | bits) != t) {
        t |= bits;
        changed = true;
      }
    }
    if (changed && queued.insert(sb->getBlockID()).second) work.push_back(sb);
  };
  while (!work.empty()) {
    const CFGBlock* b = work.back();
    work.pop_back();
    queued.erase(b->getBlockID());
    Dirs d = in[b->getBlockID()];
    for (const CFGElement& el : *b) {
      auto cs = el.getAs<CFGStmt>();
      if (!cs) continue;
      // STN-175: före och efter satsen kan ett undantag gå till hanteraren.
      const auto* toHandlers = tries.dispatches(cs->getStmt());
      if (toHandlers != nullptr)
        for (const CFGBlock* h : *toHandlers) flow(d, h);
      const ValueDecl* v = nullptr;
      Op op = opOf(cs->getStmt(), v);
      if (v == nullptr) continue;
      unsigned& cur = d[v];
      std::string name = v->getNameAsString();
      switch (op) {
        case Op::read:
          if (cur & U)
            return "reads '" + name + "' before a flush or seek (line " + line(cs->getStmt()) +
                   "; STN-171: the caller may have written it last, [filebuf], C 7.21.5.3)";
          if (cur & W)
            return "reads '" + name + "' after a write without a flush or seek (line " + line(cs->getStmt()) +
                   "; STN-171: undefined for a file buffer, [filebuf], C 7.21.5.3)";
          cur = R;
          break;
        case Op::write:
          if (cur & U)
            return "writes '" + name + "' before a seek (line " + line(cs->getStmt()) +
                   "; STN-171: the caller may have read it last, [filebuf], C 7.21.5.3)";
          if (cur & R)
            return "writes '" + name + "' after a read without a seek (line " + line(cs->getStmt()) +
                   "; STN-171: undefined for a file buffer, [filebuf], C 7.21.5.3)";
          cur = W;
          break;
        case Op::seek: cur = 0; break;
        // Efter flush() får man läsa; var den senaste läsning är det fortfarande så.
        case Op::flush: cur = (cur & U) ? unsigned(R) : (cur & ~unsigned(W)); break;
        case Op::none: break;
      }
      if (toHandlers != nullptr)
        for (const CFGBlock* h : *toHandlers) flow(d, h);
    }
    for (const CFGBlock::AdjacentBlock& succ : b->succs())
      if (const CFGBlock* sb = succ.getReachableBlock()) flow(d, sb);
  }
  return std::nullopt;
}

Reason cfgAccounting(const FunctionDecl& fd, const std::map<std::string, Callee>& callees) {
  if (!fd.hasBody()) return std::nullopt;
  ASTContext& ctx = fd.getASTContext();
  AnalysisDeclContextManager mgr(ctx);
  CFG::BuildOptions& opts = mgr.getCFGBuildOptions();
  opts.setAllAlwaysAdd();
  opts.AddImplicitDtors = true;
  opts.AddTemporaryDtors = true;
  opts.AddInitializers = true;
  opts.AddCXXDefaultInitExprInCtors = true;
  opts.AddCXXDefaultInitExprInAggregates = true;
  AnalysisDeclContext* ac = mgr.getContext(&fd);
  CFG* cfg = ac != nullptr ? ac->getCFG() : nullptr;
  if (cfg == nullptr) return std::string("G1: cannot build the control-flow graph");
  prepareCfg(*cfg);
  // seen_ delas mellan elementen: en användarfunktion som setts en gång har
  // antingen godkänts (finns i callees) eller redan gett avslag, så den
  // behöver inte prövas igen.
  UserCodeScan scan;
  // Kontraktsfunktionerna känns igen på annoteringen, som i resten av
  // LocalCheck (contractArgument), inte på namnrymden: egen kod i
  // namespace pork följs som all annan kod.
  auto contract = [](const FunctionDecl& f) { return isContractHelper(f); };
  auto runs = [&](const FunctionDecl* f) -> Reason {
    if (f == nullptr || f->isConsteval() || contract(*f) || conditionHint(*f)) return std::nullopt;
    // STN-269: an x86 builtin has no body; it is called only where the
    // checker accepted it, in the expansion of a value intrinsic.
    if (f->getBuiltinID() != 0 && f->getNameAsString().starts_with("__builtin_ia32_")) return std::nullopt;
    // STN-17: __builtin_memset (memcpy, memmove) is accounted for as the C
    // library's declaration it was recorded as.
    if (const FunctionDecl* lib = libraryDeclaration(*f); lib != nullptr) f = lib;
    // Redovisad själv: dess egen analys (transitivt i anropsgrafen) gäller.
    if (std::string u = usrOf(*f); callees.contains(u) || callees.contains(std::string(kDispatchPrefix) + u))
      return std::nullopt;
    // [class.copy.assign]/12: an implicit trivial copy or move assignment
    // copies the object representation and runs no code of the program;
    // for an array member clang's implicit body copies it with
    // __builtin_memcpy, which is that copy, not a call of its own (the
    // whole assignment is followed as for a class without an array).
    if (const auto* md = dyn_cast<CXXMethodDecl>(f);
        md != nullptr && md->isImplicit() && md->isTrivial() &&
        (md->isCopyAssignmentOperator() || md->isMoveAssignmentOperator()))
      return std::nullopt;
    for (const FunctionDecl* user : scan.from(*f)) {
      if (user->getCanonicalDecl() == fd.getCanonicalDecl()) continue;  // rekursion
      if (contract(*user)) continue;  // a misplaced requirement is not run (BRZ-4)
      std::string u = usrOf(*user);
      if (callees.contains(u) || callees.contains(std::string(kDispatchPrefix) + u)) continue;
      return "G1: '" + displayName(*user) + "' runs here (control-flow graph) but no rule accounted for it";
    }
    return std::nullopt;
  };
  // Ett uttryck som kör kod. CFG:n går inte in i defaultargument och
  // defaultinitierare (CXXDefaultArgExpr/CXXDefaultInitExpr är löv): deras
  // uttryck följs här, med temporärernas destruktorer. Lambdakroppar ingår
  // inte i children() (de granskas där de skrivs, STN-40).
  std::function<Reason(const Stmt*, bool)> stmt = [&](const Stmt* s, bool deep) -> Reason {
    if (s == nullptr) return std::nullopt;
    const FunctionDecl* f = nullptr;
    if (const auto* c = dyn_cast<CallExpr>(s)) {
      f = c->getDirectCallee();
      // STN-203: through a local function pointer: one of the functions it
      // may hold runs.
      if (f == nullptr)
        if (const VarDecl* p = pointerCalleeOf(*c)) {
          // STN-234: a target the function requires to be Stone and not throw.
          if (openFunctionPointer(*p)) return std::nullopt;
          if (auto targets = pointerTargets(*p)) {
            for (const FunctionDecl* t : *targets)
              if (auto r = runs(t)) return r;
            return std::nullopt;
          }
        }
      if (f == nullptr && !isa<CXXPseudoDestructorExpr>(c->getCallee()->IgnoreParens()))
        return std::string("G1: call through a function pointer or member pointer (control-flow graph): "
                           "the code that runs is not known");
    } else if (const auto* c = dyn_cast<CXXConstructExpr>(s)) f = c->getConstructor();
    else if (const auto* c = dyn_cast<CXXInheritedCtorInitExpr>(s)) f = c->getConstructor();
    else if (const auto* d = dyn_cast<CXXDeleteExpr>(s)) f = d->getOperatorDelete();
    else if (const auto* n = dyn_cast<CXXNewExpr>(s)) f = n->getOperatorNew();
    else if (deep) {
      if (const auto* t = dyn_cast<CXXBindTemporaryExpr>(s)) f = t->getTemporary()->getDestructor();
    }
    if (auto r = runs(f)) return r;
    if (const auto* d = dyn_cast<CXXDefaultArgExpr>(s)) return stmt(d->getExpr(), true);
    if (const auto* d = dyn_cast<CXXDefaultInitExpr>(s)) return stmt(d->getExpr(), true);
    if (deep)
      for (const Stmt* child : s->children())
        if (auto r = stmt(child, true)) return r;
    return std::nullopt;
  };
  // STN-213: the CFG holds the operand of noexcept(e) as if it ran
  // ([expr.unary.noexcept]/1: unevaluated); nothing in it runs.
  struct Unevaluated : DynamicRecursiveASTVisitor {
    std::set<const Stmt*> inside;
    void add(const Stmt* s) {
      if (s == nullptr || !inside.insert(s).second) return;
      for (const Stmt* c : s->children()) add(c);
    }
    bool VisitCXXNoexceptExpr(CXXNoexceptExpr* e) override {
      add(e->getOperand());
      return true;
    }
  } unevaluated;
  if (fd.getBody() != nullptr) unevaluated.TraverseStmt(fd.getBody());
  for (const CFGBlock* b : *cfg) {
    for (const CFGElement& el : *b) {
      Reason r;
      if (auto st = el.getAs<CFGStmt>(); st && unevaluated.inside.contains(st->getStmt())) continue;
      if (auto st = el.getAs<CFGStmt>()) r = stmt(st->getStmt(), false);
      else if (auto d = el.getAs<CFGImplicitDtor>()) r = runs(d->getDestructorDecl(ctx));
      else if (auto a = el.getAs<CFGNewAllocator>()) r = runs(a->getAllocatorExpr()->getOperatorNew());
      else if (auto c = el.getAs<CFGCleanupFunction>()) r = runs(c->getFunctionDecl());
      else if (auto i = el.getAs<CFGInitializer>()) r = stmt(i->getInitializer()->getInit(), false);
      if (r) return r;
    }
  }
  return std::nullopt;
}

// Hur funktionen kan nå sitt slut, ur CFG:n. Vägar som slutar i ett anrop av
// en noreturn-funktion eller i en throw räknas inte. En switch utan default
// kan gå förbi alla case (STN-13), också när varje uppräknare har ett.
struct EndReach {
  bool exit = false;     // utgången nås (return eller slutet)
  bool fallsOff = false; // slutet av kroppen nås utan return
};
static EndReach endReach(const FunctionDecl& fd) {
  CFG::BuildOptions opts;
  std::unique_ptr<CFG> cfg = CFG::buildCFG(&fd, fd.getBody(), &fd.getASTContext(), opts);
  if (cfg == nullptr) return {true, true};
  prepareCfg(*cfg);
  EndReach out;
  std::set<const CFGBlock*> seen;
  std::vector<const CFGBlock*> todo{&cfg->getEntry()};
  while (!todo.empty()) {
    const CFGBlock* b = todo.back();
    todo.pop_back();
    if (b == nullptr || !seen.insert(b).second) continue;
    if (b == &cfg->getExit()) {
      out.exit = true;
      continue;
    }
    if (b->hasNoReturnElement()) continue;
    const Stmt* last = nullptr;
    for (const CFGElement& e : *b)
      if (auto st = e.getAs<CFGStmt>()) last = st->getStmt();
    if (last != nullptr && isa<CXXThrowExpr>(last)) continue;
    for (const CFGBlock::AdjacentBlock& succ : b->succs()) {
      const CFGBlock* t = succ.getReachableBlock();
      // STN-175: från try-blocket till utgången går ett undantag som ingen
      // hanterare fångar, som en throw.
      if (tryOf(*b) != nullptr && t == &cfg->getExit()) continue;
      if (t == &cfg->getExit() && (last == nullptr || !isa<ReturnStmt>(last))) out.fallsOff = true;
      todo.push_back(t);
    }
  }
  return out;
}

bool mayReturnNormally(const FunctionDecl& fd) {
  return !fd.getBody() || endReach(fd).exit;
}

// STN-115: under C:s konstruktor och destruktor är objektets dynamiska typ C
// ([class.cdtor]/4); ett virtuellt anrop på objektet når den slutliga
// överskuggningen i C, och är den ren virtuell är anropet odefinierat
// ([class.abstract]/6). Objektet följs genom icke-virtuella metoder på det och
// som argument (`read(*this)`, `use(this)`) till funktioner med definition.
// `self` = parametern som är objektet, nullptr = `this`.
using SelfSeen = std::set<std::pair<const FunctionDecl*, const VarDecl*>>;
// Kan uttrycket vara objektet? Casts (`static_cast<const Port&>(*this)`), `*`
// och `&` är samma objekt; `c ? a : b` kan vara vilken gren som helst, `x, a` är a.
static bool isSelf(const Expr* e, const VarDecl* self) {
  if (e == nullptr) return false;
  e = e->IgnoreParenCasts();
  if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && (u->getOpcode() == UO_Deref || u->getOpcode() == UO_AddrOf))
    return isSelf(u->getSubExpr(), self);
  if (const auto* c = dyn_cast<AbstractConditionalOperator>(e))
    return isSelf(c->getTrueExpr(), self) || isSelf(c->getFalseExpr(), self);
  if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->getOpcode() == BO_Comma)
    return isSelf(b->getRHS(), self);
  if (self == nullptr) return isa<CXXThisExpr>(e);
  const auto* dr = dyn_cast<DeclRefExpr>(e);
  return dr != nullptr && dr->getDecl() == self;
}
// The walk over what is done with the object. With `cls` (a constructor or
// destructor of cls), a virtual call on the object reaches the final
// overrider in cls: a pure one is a reason, a defined one is followed.
// Without `cls` (a summary, FunctionFacts::objectUses), the virtual call is
// recorded in `out`. A function with no body in this unit that gets the
// object is recorded in `out` (Classify follows it in the unit that has its
// body); with no `out` it is a reason.
struct ObjectWalk {
  const CXXRecordDecl* cls = nullptr;
  FunctionFacts::ObjectUse* out = nullptr;
  SelfSeen seen;

  std::optional<std::string> in(const FunctionDecl* fn, const VarDecl* self) {
    if (fn == nullptr) return std::nullopt;
    const FunctionDecl* def = fn->getDefinition();
    if (def == nullptr) {
      if (out == nullptr)
        return "passes the object under construction or destruction to '" + fn->getQualifiedNameAsString() +
               "', whose body is not in this translation unit";
      unsigned index = FunctionFacts::kThisObject;
      if (const auto* p = dyn_cast_or_null<ParmVarDecl>(self)) index = p->getFunctionScopeIndex();
      FunctionFacts::ObjectCall call{usrOf(*fn), index, fn->getQualifiedNameAsString()};
      if (!std::ranges::contains(out->handedTo, call)) out->handedTo.push_back(std::move(call));
      return std::nullopt;
    }
    if (!seen.insert({def, self}).second) return std::nullopt;
    return on(def->getBody(), self);
  }

  std::optional<std::string> on(const Stmt* s, const VarDecl* self) {
    if (s == nullptr) return std::nullopt;
    if (const auto* call = dyn_cast<CallExpr>(s)) {
      const FunctionDecl* callee = call->getDirectCallee();
      const auto* md = dyn_cast_or_null<CXXMethodDecl>(callee);
      // The object and the explicit arguments (an operator that is a method has the object first).
      const Expr* object = nullptr;
      unsigned first = 0;
      if (const auto* mc = dyn_cast<CXXMemberCallExpr>(call)) {
        object = mc->getImplicitObjectArgument();
      } else if (isa<CXXOperatorCallExpr>(call) && md != nullptr && objectMember(md) && call->getNumArgs() > 0) {
        object = call->getArg(0);
        first = 1;
      }
      bool qualified = false;
      if (const auto* me = dyn_cast<MemberExpr>(call->getCallee()->IgnoreParens())) qualified = me->hasQualifier();
      bool dispatch = md != nullptr && md->isVirtual() && !qualified && object != nullptr;
      bool onSelf = isSelf(object, self);
      auto passesSelf = [&] {
        for (unsigned a = first; a < call->getNumArgs(); ++a)
          if (isSelf(call->getArg(a), self)) return true;
        return false;
      };
      const FunctionDecl* target = callee;
      if (dispatch && onSelf && cls == nullptr) {
        out->virtualCalls.emplace(usrOf(*md), md->getQualifiedNameAsString());
        target = nullptr;  // Classify follows the final overrider
      } else if (dispatch && onSelf) {
        // During construction the call reaches the final overrider in C.
        const CXXMethodDecl* final = md->getCorrespondingMethodInClass(cls);
        if (final == nullptr || final->isPureVirtual())
          return "calls pure virtual '" + md->getQualifiedNameAsString() +
                 "' on the object under construction or destruction";
        target = final;
      } else if (dispatch && passesSelf()) {
        return "passes the object under construction or destruction to the dispatching call '" +
               md->getQualifiedNameAsString() + "'";
      } else if (dispatch) {
        target = nullptr;  // does not reach the object
      }
      if (target != nullptr) {
        if (onSelf)
          if (auto r = in(target, nullptr)) return r;
        for (unsigned a = first; a < call->getNumArgs() && a - first < target->getNumParams(); ++a)
          if (isSelf(call->getArg(a), self))
            if (auto r = in(target, target->getParamDecl(a - first))) return r;
      }
    }
    if (const auto* ce = dyn_cast<CXXConstructExpr>(s)) {
      const CXXConstructorDecl* ctor = ce->getConstructor();
      for (unsigned a = 0; ctor != nullptr && a < ce->getNumArgs() && a < ctor->getNumParams(); ++a)
        if (isSelf(ce->getArg(a), self))
          if (auto r = in(ctor, ctor->getParamDecl(a))) return r;
    }
    for (const Stmt* c : s->children())
      if (auto r = on(c, self)) return r;
    return std::nullopt;
  }
};

// STN-115 across units: the final overrider in cls of every virtual function
// of cls and its bases (usr -> usr, "" when pure).
static std::map<std::string, std::string> finalOverriders(const CXXRecordDecl& cls) {
  std::map<std::string, std::string> out;
  std::vector<const CXXRecordDecl*> todo{&cls};
  std::set<const CXXRecordDecl*> done;
  while (!todo.empty()) {
    const CXXRecordDecl* rd = todo.back();
    todo.pop_back();
    if (rd == nullptr || (rd = rd->getDefinition()) == nullptr || !done.insert(rd).second) continue;
    for (const CXXMethodDecl* m : rd->methods()) {
      if (!m->isVirtual() || isa<CXXDestructorDecl>(m)) continue;
      const CXXMethodDecl* final = m->getCorrespondingMethodInClass(&cls);
      out.emplace(usrOf(*m), final == nullptr || final->isPureVirtual() ? std::string() : usrOf(*final));
    }
    for (const CXXBaseSpecifier& b : rd->bases()) todo.push_back(b.getType()->getAsCXXRecordDecl());
  }
  return out;
}

// STN-115 across units: what the function does with each parameter that
// may be an object under construction (a reference or pointer to a class)
// and, for a member function, with *this.
static std::map<unsigned, FunctionFacts::ObjectUse> objectUses(const FunctionDecl& fd) {
  std::map<unsigned, FunctionFacts::ObjectUse> out;
  if (!fd.hasBody()) return out;
  auto walk = [&](const VarDecl* self, unsigned index) {
    FunctionFacts::ObjectUse use;
    ObjectWalk w{nullptr, &use, {{&fd, self}}};
    // The only reason the walk gives without a class: a dispatching call.
    const std::string prefix = "passes the object under construction or destruction to ";
    auto unknown = [&](const std::string& r) { use.unknown = "hands it to " + r.substr(r.starts_with(prefix) ? prefix.size() : 0); };
    if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd))
      for (const CXXCtorInitializer* init : ctor->inits())
        if (use.unknown.empty())
          if (auto r = w.on(init->getInit(), self)) unknown(*r);
    if (use.unknown.empty())
      if (auto r = w.on(fd.getBody(), self)) unknown(*r);
    out.emplace(index, std::move(use));
  };
  if (const auto* md = dyn_cast<CXXMethodDecl>(&fd); md != nullptr && objectMember(md))
    walk(nullptr, FunctionFacts::kThisObject);
  for (const ParmVarDecl* p : fd.parameters()) {
    QualType t = p->getType();
    QualType pointee = t->isReferenceType() || t->isPointerType() ? t->getPointeeType() : QualType();
    if (!pointee.isNull() && pointee->getAsCXXRecordDecl() != nullptr) walk(p, p->getFunctionScopeIndex());
  }
  return out;
}

// STN-13: a coroutine body, the function's own or a lambda's in it.
static bool hasCoroutine(const Stmt* s) {
  if (s == nullptr) return false;
  if (isa<CoroutineBodyStmt, CoreturnStmt, CoawaitExpr, CoyieldExpr>(s)) return true;
  if (const auto* l = dyn_cast<LambdaExpr>(s)) {
    if (const CXXMethodDecl* op = l->getCallOperator(); op != nullptr && hasCoroutine(op->getBody())) return true;
  }
  for (const Stmt* c : s->children())
    if (hasCoroutine(c)) return true;
  return false;
}

// STN-114 för lambdor i kroppen: varje lambdas operator() (och instanserna av
// en generisk lambda) får inte nå slutet utan return.
static bool lambdaFallsOff(const Stmt* s);

static bool lambdaFallsOff(const Stmt* s) {
  if (s == nullptr) return false;
  if (const auto* l = dyn_cast<LambdaExpr>(s)) {
    std::vector<const FunctionDecl*> ops;
    if (const CXXMethodDecl* op = l->getCallOperator()) {
      if (const FunctionTemplateDecl* t = op->getDescribedFunctionTemplate())
        for (const FunctionDecl* inst : t->specializations()) ops.push_back(inst);
      else
        ops.push_back(op);
    }
    for (const FunctionDecl* op : ops) {
      if (op->getReturnType()->isVoidType() || !op->hasBody()) continue;
      if (endReach(*op).fallsOff || lambdaFallsOff(op->getBody())) return true;
    }
    return false;  // kroppen är redan granskad via operator()
  }
  for (const Stmt* c : s->children())
    if (lambdaFallsOff(c)) return true;
  return false;
}

namespace {

// STN-179: does the method touch one of `bad` (read, write, take the address,
// also through a member pointer, a lambda or a macro), or use `this` as more
// than the object of a member access (`*this`, `this` passed on or captured)?
struct FieldUse : DynamicRecursiveASTVisitor {
  const std::set<const FieldDecl*>& bad;
  bool touched = false;
  std::set<const CXXThisExpr*> asObject;
  std::vector<const CXXThisExpr*> uses;
  explicit FieldUse(const std::set<const FieldDecl*>& b) : bad(b) {
    ShouldVisitImplicitCode = true;
    ShouldVisitTemplateInstantiations = true;
  }
  bool isBad(const ValueDecl* d) const {
    const auto* f = dyn_cast_or_null<FieldDecl>(d);
    return f != nullptr && bad.contains(f);
  }
  bool VisitMemberExpr(MemberExpr* m) override {
    if (isBad(m->getMemberDecl())) touched = true;
    if (const auto* t = dyn_cast<CXXThisExpr>(m->getBase()->IgnoreParenImpCasts())) asObject.insert(t);
    return true;
  }
  bool VisitDeclRefExpr(DeclRefExpr* d) override {
    if (isBad(d->getDecl())) touched = true;  // &C::g
    return true;
  }
  bool VisitCXXThisExpr(CXXThisExpr* t) override {
    uses.push_back(t);
    return true;
  }
  bool clean() const {
    if (touched) return false;
    for (const CXXThisExpr* t : uses)
      if (!asObject.contains(t)) return false;
    return true;
  }
};

// STN-179: a method of a class kept from being an object type only by bad
// fields, which does not touch them and does not use the object as a whole.
// That it writes nothing in *this is the loan model's (ClangFactsSource).
std::optional<std::set<const FieldDecl*>> readsAroundBadFields(const CXXMethodDecl& md, TypeRules& types) {
  if (!objectMember(md) || !md.hasBody() || isa<CXXConstructorDecl, CXXDestructorDecl>(md) ||
      md.isCopyAssignmentOperator() || md.isMoveAssignmentOperator())
    return std::nullopt;
  const CXXRecordDecl* rd = md.getParent()->getDefinition();
  if (rd == nullptr) return std::nullopt;
  std::optional<std::set<const FieldDecl*>> bad = types.badFieldsOnly(*rd);
  if (!bad) return std::nullopt;
  if (types.reachesConcurrency(md.getASTContext().getCanonicalTagType(rd))) return std::nullopt;
  FieldUse use(*bad);
  use.TraverseStmt(const_cast<Stmt*>(md.getBody()));
  if (!use.clean()) return std::nullopt;
  return bad;
}

// STN-267: how a non-member function uses a `const C&` parameter p: a
// bad field touched through p, or p used as more than the object of a member
// access or the argument of a `const C&` parameter of a non-member function
// in the sources (not trusted, not std).
struct ParamUse : DynamicRecursiveASTVisitor {
  const ParmVarDecl& p;
  const std::set<const FieldDecl*>& bad;
  const TrustList& trust;
  std::string touched;  // the bad field
  std::set<const DeclRefExpr*> allowed;
  std::vector<const DeclRefExpr*> uses;
  ParamUse(const ParmVarDecl& param, const std::set<const FieldDecl*>& b, const TrustList& t)
      : p(param), bad(b), trust(t) {
    ShouldVisitImplicitCode = true;
    ShouldVisitTemplateInstantiations = true;
  }
  const DeclRefExpr* ofParam(const Expr* e) const {
    const auto* d = dyn_cast_or_null<DeclRefExpr>(e != nullptr ? e->IgnoreParenImpCasts() : nullptr);
    return d != nullptr && d->getDecl() == &p ? d : nullptr;
  }
  bool isBad(const ValueDecl* d) const {
    const auto* f = dyn_cast_or_null<FieldDecl>(d);
    return f != nullptr && bad.contains(f);
  }
  bool VisitMemberExpr(MemberExpr* m) override {
    if (const DeclRefExpr* d = ofParam(m->getBase())) {
      allowed.insert(d);
      if (isBad(m->getMemberDecl()) && touched.empty()) touched = m->getMemberDecl()->getNameAsString();
    }
    return true;
  }
  bool VisitDeclRefExpr(DeclRefExpr* d) override {
    if (d->getDecl() == &p) uses.push_back(d);
    if (isBad(d->getDecl()) && touched.empty()) touched = d->getDecl()->getNameAsString();  // &C::g
    return true;
  }
  bool VisitCallExpr(CallExpr* c) override {
    const FunctionDecl* callee = c->getDirectCallee();
    // A non-member operator called infix (`a == b`) passes its operands as
    // its arguments in order; a member operator is a member function.
    if (callee == nullptr || isa<CXXMethodDecl>(callee)) return true;
    const FunctionDecl* def = callee->getDefinition();
    if (def == nullptr || !def->hasBody() || library::systemDeclaration(*def) || trusted(*def)) return true;
    for (unsigned i = 0; i < c->getNumArgs() && i < callee->getNumParams(); ++i)
      if (const DeclRefExpr* d = ofParam(c->getArg(i));
          d != nullptr && callee->getASTContext().hasSameType(callee->getParamDecl(i)->getType(), p.getType()))
        allowed.insert(d);
    return true;
  }
  bool trusted(const FunctionDecl& fd) const {
    for (const FunctionDecl* r : fd.redecls())
      if (hasAnnotation(*r, Annotation::trusted)) return true;
    return trust.trustsFunction(fd.getQualifiedNameAsString()) || trust.trustsFunction(trustName(fd));
  }
  bool whole() const {
    for (const DeclRefExpr* d : uses)
      if (!allowed.contains(d)) return true;
    return false;
  }
};

// STN-267: for a `const C&` parameter of a non-member function, where only
// bad fields keep C from being an object type: "" when the function reads
// around them, the item that fails otherwise; nullopt when the rule does not
// apply (a member function, another parameter type, other obstacles).
std::optional<std::string> readsAroundBadFieldsParam(const FunctionDecl& fd, const ParmVarDecl& p,
                                                     TypeRules& types, const TrustList& trust) {
  if (isa<CXXMethodDecl>(fd) || !fd.hasBody()) return std::nullopt;
  const auto* ref = p.getType()->getAs<LValueReferenceType>();
  if (ref == nullptr) return std::nullopt;
  QualType c = ref->getPointeeType();
  if (!c.isConstQualified() || c.isVolatileQualified()) return std::nullopt;
  const CXXRecordDecl* rd = c->getAsCXXRecordDecl();
  if (rd == nullptr || (rd = rd->getDefinition()) == nullptr) return std::nullopt;
  std::optional<std::set<const FieldDecl*>> bad = types.badFieldsOnly(*rd);
  if (!bad) return std::nullopt;
  // The items in the order of the rule: 1 and 2 (3 follows from 1 for a
  // const reference), then 4.
  ParamUse use(p, *bad, trust);
  use.TraverseStmt(const_cast<Stmt*>(fd.getBody()));
  if (!use.touched.empty()) return "reads field '" + use.touched + "'";
  if (use.whole()) return "uses '" + p.getNameAsString() + "' as a whole";
  if (types.reachesConcurrency(fd.getASTContext().getCanonicalTagType(rd)))
    return rd->getNameAsString() + " contains a thread or lock type";
  return std::string();
}

// STN-180 (condition 3): a trusted function with access to the private
// fields of `rd`: a member (also a member template), a friend function, or a
// function of a nested class or of a local class in a member function, at
// any depth, which reach them as members do. Any friend class counts. Pork
// does not see a trusted body, and Stone code could reach it.
bool hasTrustedAccess(const CXXRecordDecl& rd, const TrustList& trust) {
  struct Finder : DynamicRecursiveASTVisitor {
    const TrustList& trust;
    const CXXRecordDecl& rd;
    bool found = false;
    Finder(const TrustList& t, const CXXRecordDecl& r) : trust(t), rd(r) {
      ShouldVisitTemplateInstantiations = true;
      ShouldVisitImplicitCode = true;
    }
    bool trusted(const FunctionDecl* fd) const {
      if (fd == nullptr) return false;
      for (const FunctionDecl* r : fd->redecls())
        if (hasAnnotation(*r, Annotation::trusted)) return true;
      // The names the classification matches trust lines against: a member
      // of a class template is `lib::Table::get`, not `lib::Table<int>::get`.
      std::string alias = trustAlias(*fd);
      return trust.trustsFunction(fd->getQualifiedNameAsString()) || trust.trustsFunction(trustName(*fd)) ||
             (!alias.empty() && trust.trustsFunction(alias));
    }
    bool VisitFunctionDecl(FunctionDecl* fd) override {
      found = found || trusted(fd);
      // A member defined outside the class: its body (local classes) too.
      if (const FunctionDecl* def = fd->getDefinition(); def != nullptr && def != fd && def->isOutOfLine())
        if (def->getBody() != nullptr) TraverseStmt(def->getBody());
      return !found;
    }
    bool VisitFriendDecl(FriendDecl* f) override {
      // A friend of a nested class reaches the nested class, not `rd`.
      if (f->getDeclContext() != &rd) return true;
      if (f->getFriendType() != nullptr) found = true;
      const NamedDecl* nd = f->getFriendDecl();
      if (const auto* ft = dyn_cast_or_null<FunctionTemplateDecl>(nd)) nd = ft->getTemplatedDecl();
      found = found || trusted(dyn_cast_or_null<FunctionDecl>(nd));
      return !found;
    }
  } finder(trust, rd);
  finder.TraverseDecl(const_cast<CXXRecordDecl*>(&rd));
  return finder.found;
}

// STN-180: the `fields X` assumptions a method that writes around `bad` needs,
// or nullopt when the rule does not apply (a bad field that is not private,
// a class without the assumption, trusted access).
std::optional<std::set<std::string>> fieldsAssumptions(const std::set<const FieldDecl*>& bad,
                                                       const TrustList& trust) {
  std::set<std::string> out;
  std::set<const CXXRecordDecl*> owners;
  for (const FieldDecl* f : bad) {
    if (f->getAccess() != AS_private) return std::nullopt;
    owners.insert(cast<CXXRecordDecl>(f->getParent()));
  }
  for (const CXXRecordDecl* r : owners) {
    std::string name = r->getQualifiedNameAsString();
    if (!trust.assumesFields(name) || hasTrustedAccess(*r, trust)) return std::nullopt;
    out.insert("fields " + name);
  }
  return out;
}

}  // namespace

// STN-184: an attribute on any declaration of fd that promises the compiler
// something about fd or its callers, which it optimizes on and Stone does not
// check (`const` reads through a reference, `nonnull` drops a null test).
// Only attributes written in the source: the compiler marks builtins
// (`__builtin_expect` is `const`) itself.
static std::optional<std::string> promiseAttribute(const FunctionDecl& fd) {
  if (fd.getBuiltinID() != 0) return std::nullopt;
  auto written = [](const Decl& d) -> std::optional<std::string> {
    for (const Attr* a : d.attrs()) {
      if (a->isImplicit()) continue;
      if (isa<ConstAttr>(a)) return "const";
      if (isa<PureAttr>(a)) return "pure";
      if (isa<NonNullAttr>(a)) return "nonnull";
      if (isa<ReturnsNonNullAttr>(a)) return "returns_nonnull";
      if (isa<AssumeAlignedAttr>(a)) return "assume_aligned";
      if (isa<AllocAlignAttr>(a)) return "alloc_align";
      if (isa<AllocSizeAttr>(a)) return "alloc_size";
      if (isa<RestrictAttr>(a)) return "malloc";
    }
    return std::nullopt;
  };
  for (const FunctionDecl* r : fd.redecls()) {
    if (auto w = written(*r)) return w;
    for (const ParmVarDecl* p : r->parameters())
      if (auto w = written(*p)) return w;
  }
  return std::nullopt;
}

// STN-184: a call to a function in the project that promises one of them,
// also one pork does not see the body of: `nonnull` is a requirement on the
// caller, the others a promise the caller's code is compiled on.
static std::optional<std::string> promisingCallee(const FunctionDecl& fd) {
  struct Finder : DynamicRecursiveASTVisitor {
    Finder() { ShouldVisitImplicitCode = true; }
    std::optional<std::string> out;
    bool VisitCallExpr(CallExpr* c) override {
      const FunctionDecl* f = c->getDirectCallee();
      if (out || f == nullptr || pork::library::systemDeclaration(*f))
        return true;
      if (auto a = promiseAttribute(*f)) out = "calls '" + f->getQualifiedNameAsString() + "', declared " + *a;
      return true;
    }
  } finder;
  if (fd.getBody() != nullptr) finder.TraverseStmt(const_cast<Stmt*>(fd.getBody()));
  return finder.out;
}

// STN-188: the class of a composition root: polymorphic, not abstract, a
// virtual destructor or final, no virtual base, not std's; every field, also
// in the bases, a value type or a reference (a port).
static std::optional<std::string> rootTypeProblem(const CXXRecordDecl& rd, TypeRules& types) {
  const CXXRecordDecl* def = rd.getDefinition();
  std::string name = def->getNameAsString();
  if (def->isAbstract()) return name + " is abstract";
  const CXXDestructorDecl* d = def->getDestructor();
  if (!def->hasAttr<FinalAttr>() && (d == nullptr || !d->isVirtual())) return name + " has no virtual destructor";
  std::vector<const CXXRecordDecl*> todo{def};
  while (!todo.empty()) {
    const CXXRecordDecl* c = todo.back();
    todo.pop_back();
    if (pork::library::systemDeclaration(*c)) return name + " derives from std";
    for (const FieldDecl* f : c->fields()) {
      if (f->getType()->isLValueReferenceType()) continue;  // a port
      if (auto w = types.whyNotValue(f->getType())) return "field '" + f->getNameAsString() + "' of " + name + *w;
    }
    for (const CXXBaseSpecifier& b : c->bases()) {
      const CXXRecordDecl* base = b.getType()->getAsCXXRecordDecl();
      if (base == nullptr || !base->hasDefinition() || b.isVirtual()) return name + " has a virtual base";
      todo.push_back(base->getDefinition());
    }
  }
  return std::nullopt;
}

// STN-188: a use of a local that keeps no borrow after its full expression:
// a member call or a call that returns a value type or nothing, a read of a
// field or of the whole value. `onlyConst` also requires a const member
// function (a const port may read the local while the root lives).
static bool passingUse(const DeclRefExpr& d, ASTContext& ctx, TypeRules& types, bool onlyConst) {
  if (d.refersToEnclosingVariableOrCapture()) return false;  // a lambda's capture
  auto returnsValue = [&](QualType t) {
    return t->isVoidType() || (!t->isReferenceType() && !t->isPointerType() && types.isValueType(t));
  };
  const Stmt* at = &d;
  for (;;) {
    DynTypedNodeList ps = ctx.getParentMapContext().getParents(*at);
    const Stmt* p = ps.empty() ? nullptr : ps[0].get<Stmt>();
    if (p == nullptr) return false;
    if (isa<ParenExpr>(p)) {
      at = p;
      continue;
    }
    if (const auto* ic = dyn_cast<ImplicitCastExpr>(p)) {
      if (ic->getCastKind() == CK_LValueToRValue) return true;
      if (ic->getCastKind() == CK_NoOp || ic->getCastKind() == CK_DerivedToBase ||
          ic->getCastKind() == CK_UncheckedDerivedToBase) {
        at = p;
        continue;
      }
      return false;
    }
    if (const auto* me = dyn_cast<MemberExpr>(p)) {
      if (const auto* md = dyn_cast<CXXMethodDecl>(me->getMemberDecl())) {
        if (onlyConst && !md->isConst()) return false;
        DynTypedNodeList cs = ctx.getParentMapContext().getParents(*me);
        const auto* call = cs.empty() ? nullptr : cs[0].get<CXXMemberCallExpr>();
        return call != nullptr && returnsValue(call->getType());
      }
      // a field: read as a value; before the root also assigned
      // (`reader.next = 5;`, ++, --), which keeps no borrow either
      DynTypedNodeList fs = ctx.getParentMapContext().getParents(*me);
      if (fs.empty()) return false;
      if (const auto* ic = fs[0].get<ImplicitCastExpr>()) return ic->getCastKind() == CK_LValueToRValue;
      if (onlyConst) return false;
      if (const auto* b = fs[0].get<BinaryOperator>())
        return b->isAssignmentOp() && b->getLHS()->IgnoreParens() == me && returnsValue(me->getType());
      if (const auto* u = fs[0].get<UnaryOperator>()) return u->isIncrementDecrementOp() && returnsValue(me->getType());
      return false;
    }
    if (const auto* call = dyn_cast<CallExpr>(p); call != nullptr && !onlyConst) {
      if (call->getCallee()->IgnoreParenImpCasts() == at) return false;
      return returnsValue(call->getType());
    }
    return false;
  }
}

// STN-188: the composition roots of the function, or the first reason why a
// candidate (a local of a polymorphic class with ports, rootCandidate) is
// not one.
static std::expected<std::set<const VarDecl*>, std::string> compositionRoots(const FunctionDecl& fd, TypeRules& types) {
  ASTContext& ctx = fd.getASTContext();
  struct Vars : DynamicRecursiveASTVisitor {
    std::vector<const VarDecl*> vars;
    bool VisitVarDecl(VarDecl* v) override {
      vars.push_back(v);
      return true;
    }
  } vars;
  vars.TraverseStmt(fd.getBody());
  std::set<const VarDecl*> roots;
  std::vector<RootForm> forms;
  auto rule = [](const std::string& why) { return std::unexpected(why + " (STN-188)"); };
  for (const VarDecl* v : vars.vars) {
    std::optional<RootForm> form = rootCandidate(*v, ctx);
    if (!form) continue;
    std::string name = "'" + v->getNameAsString() + "'";
    if (auto w = rootTypeProblem(*v->getType()->getAsCXXRecordDecl(), types))
      return rule("local variable " + name + " is no composition root: " + *w);
    if (!rootLoans(*form))
      return rule("local variable " + name + " is no composition root: each reference argument of its "
                  "constructor shall name a local declared alone before it in its block or an enclosing one");
    // Defined in another unit: the whole program checks it (rootConstructors).
    if (form->construct->getConstructor()->getDefinition() != nullptr)
      if (auto w = rootConstructorProblem(*form->construct->getConstructor()))
        return rule("local variable " + name + " is no composition root: " + *w);
    for (const RootLoan& l : form->loans) {
      QualType t = l.local->getType();
      if (!types.isValueType(t) && !types.polymorphicValue(t) && !roots.contains(l.local))
        return rule("local variable " + name + " borrows '" + l.local->getNameAsString() +
                    "', which is not a value, a polymorphic value or a composition root");
    }
    roots.insert(v);
    forms.push_back(*form);
  }
  // Each local is lent writable at most once, and then not also as const.
  std::map<const VarDecl*, std::pair<int, int>> lent;
  for (const RootForm& f : forms)
    for (const RootLoan& l : f.loans) (l.writable ? lent[l.local].first : lent[l.local].second) += 1;
  for (const auto& [local, n] : lent)
    if (n.first > 1 || (n.first == 1 && n.second > 0))
      return rule("'" + local->getNameAsString() + "' is lent to more than one port, one of them writable");
  // Every other use of a lent local: before the root it keeps no borrow;
  // while the root lives (to the end of the block) none, or only reads for a
  // const port.
  std::set<const Expr*> lendings;  // every root's lending arguments
  for (const RootForm& f : forms)
    for (const RootLoan& l : f.loans) lendings.insert(l.argument->IgnoreParenImpCasts());
  for (const RootForm& f : forms) {
    for (const RootLoan& l : f.loans) {
      struct Refs : DynamicRecursiveASTVisitor {
        const VarDecl* v;
        std::vector<const DeclRefExpr*> refs;
        explicit Refs(const VarDecl* v) : v(v) { ShouldVisitImplicitCode = true; ShouldVisitLambdaBody = true; }
        bool VisitDeclRefExpr(DeclRefExpr* d) override {
          if (d->getDecl() == v) refs.push_back(d);
          return true;
        }
      } refs(l.local);
      refs.TraverseStmt(fd.getBody());
      SourceManager& sm = ctx.getSourceManager();
      for (const DeclRefExpr* d : refs.refs) {
        if (lendings.contains(d)) continue;
        // The root lives from its declaration to the end of its block.
        bool during = !sm.isBeforeInTranslationUnit(d->getBeginLoc(), f.decl->getBeginLoc()) &&
                      sm.isBeforeInTranslationUnit(d->getBeginLoc(), f.block->getEndLoc());
        std::string local = "'" + l.local->getNameAsString() + "'", root = "'" + f.root->getNameAsString() + "'";
        if (during && (l.writable || !passingUse(*d, ctx, types, true)))
          return rule("uses " + local + " while the composition root " + root + " borrows it" +
                      (l.writable ? "" : " (only const member functions and reads)"));
        if (!during && !passingUse(*d, ctx, types, false))
          return rule("uses " + local + " before the composition root " + root +
                      " borrows it in a way that may keep a borrow");
      }
    }
  }
  // The root itself: no use may keep a borrow of it or reach its ports
  // (`f(root, root.port_)`, a member function that returns a reference),
  // since the loan model does not know which locals the root reaches.
  for (const RootForm& f : forms) {
    struct Refs : DynamicRecursiveASTVisitor {
      const VarDecl* v;
      std::vector<const DeclRefExpr*> refs;
      explicit Refs(const VarDecl* v) : v(v) { ShouldVisitImplicitCode = true; ShouldVisitLambdaBody = true; }
      bool VisitDeclRefExpr(DeclRefExpr* d) override {
        if (d->getDecl() == v) refs.push_back(d);
        return true;
      }
    } refs(f.root);
    refs.TraverseStmt(fd.getBody());
    for (const DeclRefExpr* d : refs.refs)
      if (!lendings.contains(d) && !passingUse(*d, ctx, types, false))
        return rule("uses the composition root '" + f.root->getNameAsString() +
                    "' in a way that may keep a borrow of it or reach its ports");
  }
  return roots;
}

const FieldDecl* localcheck::selfLockingMutexOf(const CXXRecordDecl& decl) {
  const CXXRecordDecl* rd = decl.getDefinition();
  if (rd == nullptr || rd->isLambda() || rd->isUnion() || rd->isPolymorphic() || rd->getNumBases() != 0) return nullptr;
  if (pork::library::systemDeclaration(*rd)) return nullptr;
  if (rd->friend_begin() != rd->friend_end()) return nullptr;
  // A nested class reaches the private fields too, without the lock.
  for (const Decl* d : rd->decls())
    if (const auto* inner = dyn_cast<CXXRecordDecl>(d); inner != nullptr && !inner->isInjectedClassName())
      return nullptr;
  const FieldDecl* mutex = nullptr;
  for (const FieldDecl* f : rd->fields()) {
    if (f->getAccess() != AS_private) return nullptr;
    const CXXRecordDecl* fr = f->getType().getCanonicalType()->getAsCXXRecordDecl();
    if (fr != nullptr && !f->getType()->isReferenceType() && fr->getQualifiedNameAsString() == "std::mutex") {
      if (mutex != nullptr) return nullptr;
      mutex = f;
      continue;
    }
    if (pork::conditions::conditionField(*f)) continue;  // STN-266
    if (f->isMutable()) return nullptr;
  }
  return mutex;
}

const VarDecl* regionGuard(const Stmt* statement, const FieldDecl& mutex) {
  const auto* ds = dyn_cast<DeclStmt>(statement);
  if (ds == nullptr || !ds->isSingleDecl()) return nullptr;
  const auto* vd = dyn_cast<VarDecl>(ds->getSingleDecl());
  if (vd == nullptr || vd->isStaticLocal() || vd->getType()->isReferenceType() || vd->getInit() == nullptr)
    return nullptr;
  const auto* spec =
      dyn_cast_or_null<ClassTemplateSpecializationDecl>(vd->getType().getCanonicalType()->getAsCXXRecordDecl());
  if (spec == nullptr) return nullptr;
  const std::string t = spec->getSpecializedTemplate()->getQualifiedNameAsString();
  if (t != "std::scoped_lock" && t != "std::lock_guard" && t != "std::unique_lock") return nullptr;
  const auto* ce = dyn_cast<CXXConstructExpr>(vd->getInit()->IgnoreImplicit());
  if (ce == nullptr || ce->getNumArgs() != 1) return nullptr;
  const auto* me = dyn_cast<MemberExpr>(ce->getArg(0)->IgnoreParenImpCasts());
  if (me == nullptr || me->getMemberDecl() != &mutex || !isa<CXXThisExpr>(me->getBase()->IgnoreParenImpCasts()))
    return nullptr;
  return vd;
}

// STN-238: a call that waits for another thread, or starts one that may be
// waited for under the lock (a std::jthread joins in its destructor).
bool waitsForThread(const Expr& e) {
  // A class template's name without its arguments (std::future<int> is
  // std::future), and a member as Class::member.
  auto record = [](const CXXRecordDecl* rd) {
    if (rd == nullptr) return std::string();
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
      return spec->getSpecializedTemplate()->getQualifiedNameAsString();
    return rd->getQualifiedNameAsString();
  };
  std::string n;
  if (const auto* c = dyn_cast<CallExpr>(&e)) {
    if (const auto* md = dyn_cast_or_null<CXXMethodDecl>(c->getDirectCallee()))
      n = record(md->getParent()) + "::" + md->getNameAsString();
    else if (const FunctionDecl* f = c->getDirectCallee())
      n = f->getQualifiedNameAsString();
  } else if (const auto* ce = dyn_cast<CXXConstructExpr>(&e)) {
    n = record(ce->getConstructor()->getParent());
  }
  for (const char* w : {"std::async", "std::jthread", "std::thread", "std::future", "std::shared_future",
                        "std::condition_variable", "std::condition_variable_any", "std::latch", "std::barrier",
                        "std::counting_semaphore", "std::binary_semaphore"})
    if (n == w || n.starts_with(std::string(w) + "::")) return true;
  return false;
}

Reason checkFunction(const FunctionDecl& fd, const TrustList& trust,
                     std::map<std::string, Callee>& callees,
                     Assumptions& assumedTypes,
                     std::vector<DispatchCall>* dispatchCalls, const LoanSummaries* summaries,
                     bool* writesHidden, std::map<std::string, std::string>* readOnlyCalls,
                     std::vector<FunctionFacts::OutCall>* outCalls, std::vector<std::string>* all,
                     SelfUse selfUse, FunctionFacts* cStrings, const OwnershipFacts& ownership) {
  // Mönstret (beroende kod) klassas inte; instanserna klassas var för sig.
  if (fd.isTemplated()) return "template pattern (classified per instantiation)";
  if (isInterfaceContract(fd)) {
    std::string why;
    if (contractedMethod(fd, &why) == nullptr) return why;
    const auto* cs = dyn_cast_or_null<CompoundStmt>(fd.getBody());
    if (cs == nullptr) return std::string("an interface contract needs a body");
    for (const Stmt* s : cs->body())
      if (preCondition(s) == nullptr && !postCondition(s))
        return std::string("an interface contract may only contain PORK_PRE and PORK_POST");
  }
  if (fd.isVariadic()) return "variadic function";
  // STN-115: the functions in other units that get the object under construction.
  FunctionFacts::ObjectUse cdtorUse;
  const CXXRecordDecl* cdtorClass = nullptr;
  if (const auto* md = dyn_cast<CXXMethodDecl>(&fd);
      md != nullptr && isa<CXXConstructorDecl, CXXDestructorDecl>(md) && md->getParent()->isPolymorphic()) {
    ObjectWalk w{md->getParent(), cStrings != nullptr ? &cdtorUse : nullptr, {{&fd, nullptr}}};
    if (const auto* ctor = dyn_cast<CXXConstructorDecl>(md))
      for (const CXXCtorInitializer* init : ctor->inits())
        if (auto r = w.on(init->getInit(), nullptr)) return r;
    if (auto r = w.on(fd.getBody(), nullptr)) return r;
    cdtorClass = md->getParent();
  }
  // STN-13: a coroutine (co_await, co_yield or co_return in the function or
  // in a lambda in it) is rejected for what it is, before STN-114: its body
  // may flow off the end, which ends the coroutine ([stmt.return.coroutine]).
  if (fd.hasBody() && hasCoroutine(fd.getBody()))
    return std::string("unsupported statement: a coroutine (co_await, co_yield or co_return, STN-13)");
  // STN-113: [[noreturn]] som når sitt slut; STN-114: en funktion med
  // returvärde som når slutet av kroppen utan return ([stmt.return]: odefinierat).
  if (fd.hasBody() && !fd.isMain() && !isInterfaceContract(fd) && !isa<CXXConstructorDecl, CXXDestructorDecl>(fd) &&
      (declaredNoReturn(fd) || !fd.getReturnType()->isVoidType())) {
    EndReach end = endReach(fd);
    if (declaredNoReturn(fd) && end.exit) return std::string("[[noreturn]] function may return");
    if (!fd.getReturnType()->isVoidType() && end.fallsOff)
      return std::string("the end of the function can be reached without a return");
  }
  if (fd.hasBody() && lambdaFallsOff(fd.getBody()))
    return std::string("the end of a lambda can be reached without a return");

  // From here on, with `all` (--reasons-out) every step runs and each reason
  // is recorded; `first` is what the function returns, as without `all`.
  Reason first;
  auto stop = [&](Reason r) {
    if (!r) return false;
    if (all != nullptr) all->push_back(*r);
    if (!first) first = std::move(r);
    return all == nullptr;
  };
  TypeRules types(fd.getASTContext(), trust, assumedTypes, summaries);
  types.owning().allowReset = ownership.reset();
  if (auto a = promiseAttribute(fd))
    if (stop("attribute '" + *a + "' promises the compiler what Stone does not check (STN-184)")) return first;
  if (auto c = promisingCallee(fd))
    if (stop(*c + ", which promises the compiler what Stone does not check (STN-184)")) return first;
  if (const auto* md = dyn_cast<CXXMethodDecl>(&fd)) {
    Reason mr = types.methodReason(*md);
    if (mr && selfUse != SelfUse::unknown)
      if (auto bad = readsAroundBadFields(*md, types)) {
        if (selfUse == SelfUse::readsOnly) {
          mr.reset();  // STN-179
        } else if (auto assumed = bad->empty() ? std::optional<std::set<std::string>>()
                                               : fieldsAssumptions(*bad, trust)) {
          // STN-180 needs a bad field to write around: a class kept from
          // being an object type only by its copy or move members has none.
          mr.reset();  // STN-180
          assumedTypes.insert(assumed->begin(), assumed->end());
        }
      }
    if (stop(mr)) return first;
  }

  // Returtyp: värdetyp, eller `const T&` (T värdetyp) som pekar in i *this
  // (const metod) eller en const&-parameter, se Checker::refReturnSource.
  // `const T*` (T värdetyp): en pekare som kan vara null, se pointerReturnSource.
  QualType ret = fd.getReturnType();
  bool refReturn = false, pointerReturn = false, thisReturn = false, memberRef = false, mutableReturn = false;
  const ParmVarDecl* streamReturn = nullptr;
  QualType pointee = ret->getPointeeType();  // referens eller pekare
  const CXXRecordDecl* port = ret->isLValueReferenceType() ? pointee->getAsCXXRecordDecl() : nullptr;
  if (port != nullptr && (!port->hasDefinition() || !types.isInterface(*port->getDefinition()))) port = nullptr;
  // Only where a port array of that interface is at hand: a member function
  // of a class with one.
  if (const auto* md = dyn_cast<CXXMethodDecl>(&fd); port != nullptr && md != nullptr) {
    const ASTContext& ctx = fd.getASTContext();
    bool has = false;
    for (const FieldDecl* f : md->getParent()->fields())
      if (QualType t = portArrayTarget(f->getType()); !t.isNull() && ctx.hasSameUnqualifiedType(t, pointee)) has = true;
    if (!has) port = nullptr;
  } else {
    port = nullptr;
  }
  if (const FieldDecl* ports = port != nullptr ? portAccessor(fd) : nullptr;
      ports != nullptr && types.isPortArray(ports->getType())) {
    // STN-51: `return ports_[i];`, an element of a port array of *this.
  } else if (port != nullptr) {
    // STN-51: a port does not leave a function; name the forms that work.
    if (stop("return type " + types.typeName(ret) +
             " (a port may not leave a function (STN-51): write `ports_[i].get()` where it is used, or return "
             "`ports_[i]` from a private, non-virtual member function whose other statements are PORK_PRE, "
             "assert or a local index variable)"))
      return first;
  } else if (!pointee.isNull() && (ret->isLValueReferenceType() || ret->isPointerType()) && pointee.isConstQualified()) {
    if (const auto* md = dyn_cast<CXXMethodDecl>(&fd); md != nullptr && objectMember(md) && !md->isConst()) {
      if (stop("return type " + types.typeName(ret) + " needs a const method")) return first;
    } else if (ret->isPointerType() && TypeRules::opaqueClass(pointee) && !pointee.isVolatileQualified()) {
      // STN-181: `const T*` to a class without a definition in the unit.
    } else if (auto w = types.whyNotValue(pointee.getUnqualifiedType())) {
      if (stop("return type " + types.typeName(ret) + *w)) return first;
    }
    (ret->isPointerType() ? pointerReturn : refReturn) = true;
  } else if (ret->isPointerType() && types.owning().releases(&fd)) {
    pointerReturn = true;
  } else if (TypeRules::forwardingIterator(fd) != nullptr) {
    // STN-222: `auto begin() const { return items.begin(); }`, an iterator
    // into a field; Checker allows a call of it only in a range-for.
  } else if (lockedAccessor(fd) != nullptr) {
    // STN-238 (experiment): `T&` to a self-locking object with static storage.
  } else if (returnsThis(fd)) {
    thisReturn = true;  // STN-73: bara `return *this;`, se Checker
  } else if (userInserter(fd)) {
    streamReturn = fd.getParamDecl(0);  // STN-170, se Checker::streamReturnSource
  } else if (const ParmVarDecl* os = returnedStreamParameter(fd)) {
    streamReturn = os;  // STN-170: the same, whatever the function's name
  } else if (returnsMemberRef(fd)) {
    if (auto w = types.whyNotValue(pointee.getUnqualifiedType()))  // STN-76
      if (stop("return type " + types.typeName(ret) + *w)) return first;
    memberRef = true;
  } else if (!pointee.isNull() && (ret->isLValueReferenceType() || ret->isPointerType()) &&
             !pointee.isVolatileQualified() && !isInstanceMethod(fd)) {
    // STN-10, STN-11: `T&` or `T*` to a value type from a function that is
    // not a member function of an object: a writable loan of what a
    // parameter refers to, exclusive at the caller (the loan model).
    if (auto w = types.whyNotValue(pointee.getUnqualifiedType()))
      if (stop("return type " + types.typeName(ret) + *w)) return first;
    (ret->isPointerType() ? pointerReturn : refReturn) = true;
    mutableReturn = true;
  } else if (const CXXRecordDecl* cl = ret->getAsCXXRecordDecl();
             cl != nullptr && cl->isLambda() && types.returnedClosure(*cl, &fd)) {
    // STN-225: the closure of a lambda written here, which reads what it
    // captures by reference; the loan model checks what it borrows.
  } else if (!ret->isVoidType()) {
    if (auto w = types.whyNotValue(ret); w && !types.polymorphicValue(ret))
      if (stop("return type " + types.typeName(ret) + *w)) return first;
  }

  // STN-187: main(int argc, char** argv) with argc and argv used only in
  // `std::vector<std::string> args(argv, argv + argc);`.
  // Or argv[k] read after a guard on argc (argvReadsOf).
  const VarDecl* argvCopy = nullptr;
  std::optional<ArgvReads> argvReads;
  if (isMainWithArgv(fd)) {
    auto copy = argvCopyOf(fd);
    if (copy) {
      argvCopy = *copy;
    } else if (auto reads = argvReadsOf(fd)) {
      argvReads = std::move(*reads);
    } else {
      if (stop(reads.error())) return first;
    }
  }
  std::set<const VarDecl*> roots;
  if (fd.hasBody()) {
    auto r = compositionRoots(fd, types);
    if (!r) {
      if (stop(r.error())) return first;
    } else {
      roots = std::move(*r);
    }
  }
  std::vector<const ParmVarDecl*> aroundParams;  // STN-267
  for (const ParmVarDecl* p : fd.parameters()) {
    if (argvCopy != nullptr || argvReads) break;  // STN-187: both parameters are the command line
    if (isOutputStreamRef(p->getType())) continue;  // STN-170: en utström
    if (isInputStreamRef(p->getType())) continue;   // STN-171: en inström
    if (isIOStreamRef(p->getType())) continue;      // STN-171 del 3: båda hållen
    Reason pr = types.paramReason(*p);
    if (pr)
      if (auto around = readsAroundBadFieldsParam(fd, *p, types, trust)) {  // STN-267
        if (around->empty()) {
          aroundParams.push_back(p);
          continue;
        }
        if (pr->ends_with(")")) pr->insert(pr->size() - 1, "; STN-267: " + *around);
        else *pr += " (STN-267: " + *around + ")";
      }
    if (stop(pr)) return first;
  }

  Checker checker(types, callees, &ownership);
  if (stop(inspectLocks(fd, types, checker, cStrings))) return first;
  std::vector<std::string> later;  // the checker's reasons after its first one
  if (all != nullptr) checker.collectAll(&later);
  checker.recordDispatchCalls(dispatchCalls);
  Checker::Effects effects;
  checker.recordEffects(&effects);
  if (refReturn) checker.allowRefReturn();
  if (pointerReturn) checker.allowPointerReturn();
  if (mutableReturn) checker.allowMutableReturn();
  if (streamReturn != nullptr) checker.allowStreamReturn(streamReturn);
  if (thisReturn) checker.allowThisReturn();
  if (memberRef) checker.allowMemberRef();
  for (const ParmVarDecl* p : aroundParams) checker.allowAroundParameter(p);
  if (argvCopy != nullptr) checker.allowArgvCopy(argvCopy);
  if (argvReads) checker.allowArgvReads(argvReads->reads);
  checker.allowArrayPositions(arrayPositions(  // STN-191
      fd.getBody(), fd.getASTContext(),
      [&types](const FunctionDecl& f, unsigned i, unsigned j) { return types.libraryInterval(f, i, j); }));
  if (!roots.empty()) checker.allowRoots(std::move(roots));
  // STN-223: a function pointer parameter: its targets are callees.
  for (const ParmVarDecl* p : fd.parameters())
    if (p->getType()->isFunctionPointerType() && localFunctionPointer(*p))
      if (stop(checker.functionPointerParameter(*p))) return first;
  if (const auto* md = dyn_cast<CXXMethodDecl>(&fd))  // STN-173
    if (auto v = viewOf(*md->getParent(), types.trust())) {
      if (stop(viewMemberProblem(*md, *v))) return first;
      if (matchesViewMember(*md, *v)) checker.allowViewField(*md, *v);
    }
  LocalInit init = localInitialization(fd, summaries);
  if (auto maybe = maybeUnassignedLocals(fd)) {
    // Clangs analys ser inte att en loop med konstanta gränser går
    // minst ett varv; localInitialization har visat att den skriver först.
    if (init.cfg)
      for (const VarDecl* v : init.loopScalars) maybe->erase(v);
    if (init.cfg)
      for (const VarDecl* v : init.aliasScalars) maybe->erase(v);
    std::optional<EarlyUses> early = earlyUses(fd, init.cfg ? init.outArgs : std::set<const Expr*>{});
    if (!early) {
      if (stop(std::string("cannot decide where locals without initializer are assigned"))) return first;
    } else {
      checker.allowUnassigned(fd, std::move(*maybe), std::move(early->addresses), std::move(early->assignedRefs));
      if (auto read = inputAssignedLocals(fd)) checker.allowInputAssigned(std::move(*read));  // STN-171
      if (init.cfg) checker.allowAliasInit(init.aliasAddresses, init.aliasCaptures);
    }
  }
  if (init.cfg) checker.allowOutInit(init.structs, init.outArgs, init.why);
  checker.setLiveness(fd, liveAfterStatements(fd));
  if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd))
    if (stop(checker.ctorInits(*ctor))) return first;
  for (const ParmVarDecl* p : fd.parameters())  // STN-68: värdeparametrar förstörs
    if (stop(checker.destroyed(p->getType()))) return first;
  if (const auto* dtor = dyn_cast<CXXDestructorDecl>(&fd))
    if (stop(checker.destroyedMembers(*dtor->getParent()))) return first;
  if (stop(checker.body(fd.getBody(), &fd))) return first;
  if (all != nullptr) all->insert(all->end(), later.begin(), later.end());
  {
    IteratorOrigins origins(fd.getASTContext(), fd.getReturnType());
    origins.TraverseStmt(fd.getBody());
    if (stop(origins.reason)) return first;
  }
  // The accounting (G1) checks that a rule looked at each part of the
  // function. After a reason, the rest of that statement was never looked at,
  // so with --reasons-out it would only repeat the reasons found: it runs only
  // when there is none.
  if (!first && stop(cfgAccounting(fd, callees))) return first;
  if (stop(streamDirections(fd))) return first;  // STN-171 del 3
  Reason r = first;
  // STN-236: whatever the verdict, the writes through shared ownership and
  // the shared owners sent to other threads count for the whole program.
  if (cStrings != nullptr) {
    cStrings->sharedWrites = effects.sharedWrites;
    cStrings->sharedSent = effects.sharedSent;
  }
  // Only for a function without reasons: the checks between functions
  // (Classify) use these, and they must not change with --reasons-out.
  if (!r) {
    if (writesHidden != nullptr) *writesHidden = effects.writesHidden;
    if (readOnlyCalls != nullptr) *readOnlyCalls = std::move(effects.readOnlyCalls);
    if (outCalls != nullptr && init.cfg) *outCalls = std::move(init.conditions);
    if (cStrings != nullptr) {
      cStrings->cStringParams = std::move(effects.cStringParams);
      cStrings->cStringCalls = std::move(effects.cStringCalls);
      cStrings->cStringForwards = std::move(effects.cStringForwards);
      cStrings->noThrowCalls = std::move(effects.noThrowCalls);
      cStrings->callableOrder = std::move(effects.callableOrder);
      cStrings->objectUses = objectUses(fd);
      if (cdtorClass != nullptr && !cdtorUse.handedTo.empty()) {
        cStrings->cdtorCalls = std::move(cdtorUse.handedTo);
        cStrings->finalOverriders = finalOverriders(*cdtorClass);
      }
    }
  }
  return r;
}

// Alternativen i en std::variant<A, B, ...>.
std::vector<QualType> variantAlternatives(const ClassTemplateSpecializationDecl& spec) {
  std::vector<QualType> out;
  for (const TemplateArgument& a : spec.getTemplateArgs().asArray()) {
    if (a.getKind() == TemplateArgument::Pack) {
      for (const TemplateArgument& p : a.pack_elements()) out.push_back(p.getAsType());
    } else if (a.getKind() == TemplateArgument::Type) {
      out.push_back(a.getAsType());
    }
  }
  return out;
}

// operator() för ett alternativ: instansen av en generisk lambda vars
// första parameter är alternativet, annars den enda operatorn.
const CXXMethodDecl* callOperatorFor(const LambdaExpr& le, QualType alt) {
  const CXXMethodDecl* op = le.getCallOperator();
  const FunctionTemplateDecl* ft = op->getDescribedFunctionTemplate();
  if (ft == nullptr) return op;
  for (const FunctionDecl* s : ft->specializations()) {
    if (s->getNumParams() < 1) continue;
    QualType p = s->getParamDecl(0)->getType().getNonReferenceType().getUnqualifiedType();
    if (s->getASTContext().hasSameUnqualifiedType(p, alt)) return llvm::cast<CXXMethodDecl>(s);
  }
  return nullptr;
}

const CXXMethodDecl* callOperatorForAll(const LambdaExpr& le, const std::vector<QualType>& alts) {
  const CXXMethodDecl* op = le.getCallOperator();
  auto matches = [&](const FunctionDecl& f) {
    if (f.getNumParams() != alts.size()) return false;
    for (unsigned i = 0; i < alts.size(); ++i) {
      QualType p = f.getParamDecl(i)->getType().getNonReferenceType().getUnqualifiedType();
      if (!f.getASTContext().hasSameUnqualifiedType(p, alts[i])) return false;
    }
    return true;
  };
  const FunctionTemplateDecl* ft = op->getDescribedFunctionTemplate();
  if (ft == nullptr) return op->getNumParams() == alts.size() ? op : nullptr;
  for (const FunctionDecl* s : ft->specializations())
    if (matches(*s)) return llvm::cast<CXXMethodDecl>(s);
  return nullptr;
}

std::vector<std::vector<std::size_t>> visitCombinations(const std::vector<std::size_t>& counts, std::size_t limit) {
  std::size_t total = 1;
  for (std::size_t n : counts) {
    if (n == 0 || total > limit / n) return {};
    total *= n;
  }
  std::vector<std::vector<std::size_t>> out;
  std::vector<std::size_t> at(counts.size(), 0);
  for (std::size_t k = 0; k < total; ++k) {
    out.push_back(at);
    for (std::size_t i = counts.size(); i-- > 0;) {
      if (++at[i] < counts[i]) break;
      at[i] = 0;
    }
  }
  return out;
}

std::optional<std::vector<const LambdaExpr*>> overloadSetOfLambdas(const Expr* e) {
  auto strip = [](const Expr* x) {
    for (;;) {
      x = x->IgnoreParens()->IgnoreImplicit();
      if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(x)) x = m->getSubExpr();
      else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(x)) x = b->getSubExpr();
      else if (const auto* f = dyn_cast<CXXFunctionalCastExpr>(x)) x = f->getSubExpr();
      else break;
    }
    return x;
  };
  e = strip(e);
  llvm::ArrayRef<Expr*> inits;
  if (const auto* il = dyn_cast<InitListExpr>(e)) {
    if (il->isSyntacticForm() && il->getSemanticForm() != nullptr) il = il->getSemanticForm();
    inits = il->inits();
  } else if (const auto* pl = dyn_cast<CXXParenListInitExpr>(e)) {
    inits = pl->getInitExprs();
  } else {
    return std::nullopt;
  }
  const CXXRecordDecl* rd = e->getType()->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition() || rd->isLambda() || !rd->isAggregate() || rd->isPolymorphic() ||
      rd->isUnion() || !rd->field_empty() || rd->getNumBases() == 0 || rd->getNumBases() != inits.size() ||
      rd->getNumVBases() != 0)
    return std::nullopt;
  for (const CXXBaseSpecifier& b : rd->bases()) {
    const CXXRecordDecl* base = b.getType()->getAsCXXRecordDecl();
    if (base == nullptr || !base->isLambda() || b.getAccessSpecifier() != AS_public) return std::nullopt;
  }
  for (const Decl* d : rd->decls()) {
    if (d->isImplicit() || isa<UsingDecl, UsingPackDecl, UsingShadowDecl, AccessSpecDecl>(d)) continue;
    if (const auto* rec = dyn_cast<CXXRecordDecl>(d); rec != nullptr && rec->isInjectedClassName()) continue;
    return std::nullopt;
  }
  std::vector<const LambdaExpr*> out;
  for (const Expr* init : inits) {
    const Expr* x = strip(init);
    if (const auto* ce = dyn_cast<CXXConstructExpr>(x); ce != nullptr && ce->getNumArgs() == 1 &&
                                                         (ce->getConstructor()->isCopyOrMoveConstructor()))
      x = strip(ce->getArg(0));
    const auto* le = dyn_cast<LambdaExpr>(x);
    if (le == nullptr) return std::nullopt;
    out.push_back(le);
  }
  return out;
}

}  // namespace pork
