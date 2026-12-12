#include "LocalCheck.hpp"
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

#include <clang/AST/Attr.h>
#include <clang/AST/CXXInheritance.h>
#include <clang/AST/FormatString.h>
#include <clang/AST/ParentMap.h>
#include <clang/AST/ParentMapContext.h>
#include <clang/AST/RecursiveASTVisitor.h>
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

std::string usrOf(const Decl& d) {
  llvm::SmallString<128> buf;
  if (index::generateUSRForDecl(&d, buf)) return {};  // true = misslyckades
  return std::string(buf);
}

std::string displayName(const FunctionDecl& fd) {
  std::string out;
  llvm::raw_string_ostream os(out);
  fd.getNameForDiagnostic(os, fd.getASTContext().getPrintingPolicy(), /*Qualified=*/true);
  return out;
}

bool hasAnnotation(const FunctionDecl& fd, std::string_view annotation) {
  auto annotated = [&](const FunctionDecl& d) {
    for (const FunctionDecl* r : d.redecls())
      for (const auto* a : r->specific_attrs<AnnotateAttr>())
        if (std::string_view(a->getAnnotation()) == annotation) return true;
    return false;
  };
  if (annotated(fd)) return true;
  const FunctionDecl* pattern = fd.getTemplateInstantiationPattern();
  return pattern != nullptr && annotated(*pattern);
}

bool isContractHelper(const FunctionDecl& fd) {
  const FunctionDecl* p = fd.getPrimaryTemplate() != nullptr ? fd.getPrimaryTemplate()->getTemplatedDecl() : &fd;
  for (const char* a : {"pork::pre", "pork::post", "pork::unchanged", "pork::old", "pork::depends", "pork::depends_result"})
    if (hasAnnotation(*p, a) || hasAnnotation(fd, a)) return true;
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
  const FunctionDecl* p = callee->getPrimaryTemplate() != nullptr ? callee->getPrimaryTemplate()->getTemplatedDecl() : callee;
  bool r = hasAnnotation(*p, "pork::depends_result");
  if (!r && !hasAnnotation(*p, "pork::depends")) return nullptr;
  if (result != nullptr) *result = r;
  return c;
}


namespace {
// std::unique_ptr<T, D> (STN-69, STN-90).
bool isUniquePtrType(QualType t) {
  const auto* rd = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  return rd != nullptr && rd->getSpecializedTemplate()->getQualifiedNameAsString() == "std::unique_ptr";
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
bool calls(const CallExpr& c, std::initializer_list<const char*> annotations) {
  auto annotated = [&](const FunctionDecl& fd) {
    const FunctionDecl* p = fd.getPrimaryTemplate() != nullptr ? fd.getPrimaryTemplate()->getTemplatedDecl() : &fd;
    return std::ranges::any_of(annotations, [&](const char* a) { return hasAnnotation(*p, a); });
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
}  // namespace

bool isRequirementCall(const CallExpr& c) { return calls(c, {"pork::depends", "pork::depends_result"}); }

std::vector<const CallExpr*> leadingRequirements(const FunctionDecl& fd) {
  std::vector<const CallExpr*> out;
  const auto* body = dyn_cast_or_null<CompoundStmt>(fd.getBody());
  if (body == nullptr) return out;
  const ASTContext& ctx = fd.getASTContext();
  // Kontraktsanropen känns igen också i ett mallmönster (olöst uppslagning).
  for (const Stmt* s : body->body()) {
    const CallExpr* c = statementCall(s);
    if (c != nullptr && isRequirementCall(*c)) {
      out.push_back(c);
      continue;
    }
    if ((c != nullptr && calls(*c, {"pork::pre", "pork::post", "pork::unchanged"})) ||
        assertMacro(s, ctx.getSourceManager(), ctx.getLangOpts()) ||
        disabledAssert(s, ctx.getSourceManager(), ctx.getLangOpts()) ||
        (fd.isTemplated() && wholeAssertExpansion(s, ctx.getSourceManager(), ctx.getLangOpts())))
      continue;
    break;
  }
  return out;
}

namespace {
// STN-186 (defined further down).
void collectOwnerTypes(QualType t, const ASTContext& ctx, std::set<std::string>& out,
                       std::set<const CXXRecordDecl*>& seen, bool intoProgram = true);
std::string ownerTypeName(QualType t, const ASTContext& ctx);
struct OwnedPointee {
  QualType to;   // the owner's element type the pointer may become
  bool direct;   // the argument itself is the pointer (not one inside a pair, tuple, aggregate)
};
std::vector<OwnedPointee> ownedPointees(QualType t, const ASTContext& ctx, const std::set<std::string>& owned);

class RequirementFinder : public RecursiveASTVisitor<RequirementFinder> {
 public:
  std::vector<const CallExpr*> found;
  bool VisitCallExpr(CallExpr* c) {
    if (isRequirementCall(*c)) found.push_back(c);
    return true;
  }
  // En lokal klass är egna funktioner med egna krav (analyseras för sig).
  bool TraverseCXXRecordDecl(CXXRecordDecl* rd) {
    return rd->isLambda() ? RecursiveASTVisitor::TraverseCXXRecordDecl(rd) : true;
  }
  // Ett defaultargument står utanför kroppen: varken funktionen som
  // deklarerar det eller anroparen som använder standardvärdet äger det
  // (ClangFactsSource rapporterar det där det står).
  bool TraverseCXXDefaultArgExpr(CXXDefaultArgExpr*) { return true; }
  // Samma för en fältinitierare som en konstruktor använder (står vid fältet).
  bool TraverseCXXDefaultInitExpr(CXXDefaultInitExpr*) { return true; }
  bool TraverseParmVarDecl(ParmVarDecl*) { return true; }
  bool shouldVisitLambdaBody() const { return true; }
  bool shouldVisitImplicitCode() const { return true; }
};
}  // namespace

std::vector<const CallExpr*> allRequirements(const FunctionDecl& fd) {
  RequirementFinder finder;
  finder.TraverseDecl(const_cast<FunctionDecl*>(&fd));
  return finder.found;
}

// PORK_PRE(c) när pork analyserar: ett anrop till pork::pre(bool).
const Expr* preCondition(const Stmt* s) {
  const auto* e = dyn_cast_or_null<Expr>(s);
  if (e == nullptr) return nullptr;
  e = e->IgnoreParens();
  if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr()->IgnoreParens();
  const auto* c = dyn_cast<CallExpr>(e);
  if (c == nullptr || c->getNumArgs() != 1) return nullptr;
  const FunctionDecl* callee = c->getDirectCallee();
  if (callee == nullptr || !hasAnnotation(*callee, "pork::pre")) return nullptr;
  return c->getArg(0);
}

// PORK_POST(r, c) när pork analyserar: pork::post([&](R r) -> bool { return c; }).
const LambdaExpr* postCondition(const Stmt* s) {
  const auto* e = dyn_cast_or_null<Expr>(s);
  if (e == nullptr) return nullptr;
  e = e->IgnoreParens();
  if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr()->IgnoreParens();
  const auto* c = dyn_cast<CallExpr>(e);
  if (c == nullptr || c->getNumArgs() != 1) return nullptr;
  const FunctionDecl* callee = c->getDirectCallee();
  if (callee == nullptr || !hasAnnotation(*callee, "pork::post")) return nullptr;
  const Expr* arg = c->getArg(0)->IgnoreImplicit();
  if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(arg)) arg = m->getSubExpr()->IgnoreImplicit();
  return dyn_cast<LambdaExpr>(arg);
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
  if (callee == nullptr || !hasAnnotation(*callee, "pork::unchanged")) return nullptr;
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
  const FunctionDecl* p = callee->getPrimaryTemplate() != nullptr ? callee->getPrimaryTemplate()->getTemplatedDecl() : callee;
  if (!hasAnnotation(*p, "pork::old") && !hasAnnotation(*callee, "pork::old")) return nullptr;
  const Expr* arg = c->getArg(0)->IgnoreImplicit();
  if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(arg)) arg = m->getSubExpr()->IgnoreImplicit();
  return arg;
}

const Expr* postConditionExpr(const LambdaExpr& le) {
  const auto* body = dyn_cast_or_null<CompoundStmt>(le.getCallOperator()->getBody());
  if (body == nullptr || body->size() != 1) return nullptr;
  const auto* r = dyn_cast<ReturnStmt>(body->body_front());
  return r != nullptr ? r->getRetValue() : nullptr;
}

// Namnet som matchas mot trust-listan: kvalificerat, utan templateargument.
// Medlemmar i en klasstemplate-instans får mallens namn:
// std::optional<int>::has_value -> "std::optional::has_value".
// En C-funktion i det globala namnrummet (glibc:s ::sqrt) som std exporterar
// med en using-deklaration (`namespace std { using ::sqrt; }` i <cmath>).
static bool reexportedByStd(const FunctionDecl& fd) {
  if (!fd.getDeclContext()->getRedeclContext()->isTranslationUnit() || fd.getDeclName().isEmpty()) return false;
  ASTContext& ctx = fd.getASTContext();
  if (!ctx.getSourceManager().isInSystemHeader(fd.getLocation())) return false;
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

// En std::ranges-algoritm heter som objektet, i typens namnrymd:
// `std::ranges::__find_if_fn::operator()` -> "std::ranges::find_if".
static std::string niebloidName(const FunctionDecl& fd) {
  std::string algorithm = niebloid(fd);
  if (algorithm.empty()) return {};
  const auto* ns = dyn_cast<NamespaceDecl>(cast<CXXMethodDecl>(fd).getParent()->getDeclContext()->getRedeclContext());
  // En CPO (std::ranges::__access::_Size) heter som objektet i std::ranges.
  if (ns != nullptr && ns->getName().starts_with("__"))
    ns = dyn_cast<NamespaceDecl>(ns->getDeclContext()->getRedeclContext());
  return ns != nullptr ? ns->getQualifiedNameAsString() + "::" + algorithm : std::string();
}

// std::variant's converting constructor and assignment ([variant.ctor]/14,
// [variant.assign]) copy-initialise the chosen alternative: an owner whose
// constructor from a raw pointer is explicit (std::unique_ptr,
// std::shared_ptr) is never chosen for a pointer argument. Not the
// in_place forms or emplace, which direct-initialise.
static bool variantConversion(const FunctionDecl& fd) {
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

// A pointer argument of a non-template member function of a std container
// whose parameter is itself a pointer (`m[&ship]`, `m.find(p)`, `s.erase(p)`
// with a key `const T*`): the container stores or compares the pointer as
// a pointer; it builds no owner from it. Member templates (emplace,
// try_emplace, insert(P&&)) may, and stay origins.
static bool keptAsPointer(const FunctionDecl& fd, unsigned param) {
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

// The qualified name of a template nested in a class template specialization
// carries the enclosing class's arguments (`std::_Flat_map_impl<int, ...>::
// _Iterator`); trust lists name it without them (`std::_Flat_map_impl::_Iterator`).
static std::string withoutTemplateArgs(const std::string& qn) {
  std::string out;
  int depth = 0;
  for (char c : qn) {
    if (c == '<') ++depth;
    else if (c == '>' && depth > 0) --depth;
    else if (depth == 0) out += c;
  }
  return out;
}

std::string trustAlias(const FunctionDecl& fd) {
  if (!niebloidName(fd).empty()) return fd.getQualifiedNameAsString();
  return reexportedByStd(fd) ? fd.getQualifiedNameAsString() : std::string();
}

// STN-182: `__builtin_expect(e, c)` gives e; the compiler defines it, and
// the arguments are checked as any expression.
static bool conditionHint(const FunctionDecl& f) {
  unsigned id = f.getBuiltinID();
  return id == Builtin::BI__builtin_expect || id == Builtin::BI__builtin_expect_with_probability;
}

// a class nested in a std class template (`iota_view<int, int>::
// _Iterator`, `transform_view<V, F>::_Iterator<true>`) is named by the
// templates without their arguments (`std::ranges::iota_view::_Iterator`),
// so one trust line covers every instance. Empty for other classes.
std::string nestedStdClassName(const CXXRecordDecl& rd) {
  std::vector<const CXXRecordDecl*> chain;
  for (const DeclContext* dc = &rd; const auto* r = dyn_cast<CXXRecordDecl>(dc); dc = r->getDeclContext())
    chain.push_back(r);
  if (chain.size() < 2 || !chain.back()->isInStdNamespace()) return {};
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
static std::string assumptionClass(const CXXRecordDecl& rd, const std::string& tmpl) {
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
static std::string assumptionGroup(const FunctionDecl& fd) {
  const auto* md = dyn_cast<CXXMethodDecl>(&fd);
  if (md == nullptr || !fd.getASTContext().getSourceManager().isInSystemHeader(fd.getLocation())) return "";
  std::string name = trustName(fd);
  std::size_t colon = name.rfind("::");
  if (colon == std::string::npos) return "";
  std::string cls = name.substr(0, colon);
  std::size_t before = cls.rfind("::");
  if (cls.substr(before == std::string::npos ? 0 : before + 2) != md->getParent()->getName()) return "";
  return assumptionClass(*md->getParent(), cls);
}

// Kvalificerat namn med templateargument, t.ex. "Box<Holder>".
std::string recordName(const CXXRecordDecl& rd) {
  std::string out;
  llvm::raw_string_ostream os(out);
  rd.getNameForDiagnostic(os, rd.getASTContext().getPrintingPolicy(), /*Qualified=*/true);
  return out;
}

namespace {

// Ett delobjekt: en direkt bas eller ett fält, i initieringsordning (P-c i
// docs/stone_model.md). Allt som handlar om initiering, värdetyper,
// destruktorer och `hasFields` går genom subobjects(): en ny sorts delobjekt
// blir en ändring på ett ställe.
struct Subobject {
  const CXXBaseSpecifier* base = nullptr;  // eller
  const FieldDecl* field = nullptr;
  QualType type() const { return base != nullptr ? base->getType() : field->getType(); }
};
std::vector<Subobject> subobjects(const CXXRecordDecl& rd);
bool hasFields(QualType t);
std::optional<std::string> repeatedBase(const CXXRecordDecl& rd);

// ---------------------------------------------------------------------------
// Typregler: vad är en värdetyp?
// ---------------------------------------------------------------------------

// STN-67: egen kod som en funktion i en systemheader kan köra. Följer de
// instansierade kropparna (och implicita specialmedlemmar) tills den når
// funktioner som användaren skrivit; de är anrop som Stone kräver.
class UserCodeScan {
 public:
  explicit UserCodeScan(const SourceManager& sm) : sm_(sm) {}

  std::vector<const FunctionDecl*> from(const FunctionDecl& f) {
    out_.clear();
    exprs_.clear();
    implicitCtors_.clear();
    function(f);
    return out_;
  }

  // Implicita standardkonstruktorer i användarens klasser som koden kör
  // efter senaste from() (STN-122).
  const std::vector<const CXXConstructorDecl*>& implicitCtors() const { return implicitCtors_; }

  // Uttryck i användarkod som den granskade koden utvärderar efter senaste
  // from(): standardargument till användarens funktioner och initierare av
  // fält i användarens klasser (`std::vector<Agg> v(3)` med
  // `struct Agg { unsigned v = current_setting; }`). De står i användarkod men
  // utvärderas här, där inget annat granskar dem (STN-30).
  const std::vector<const Expr*>& exprs() const { return exprs_; }

 private:
  void function(const FunctionDecl& f) {
    if (!seen_.insert(f.getCanonicalDecl()).second) return;
    const auto* md = dyn_cast<CXXMethodDecl>(&f);
    // Lambdans operator() granskas där den skrivs (STN-40); closure-typens
    // destruktor och kopiering följs (fångsterna).
    if (md != nullptr && md->getParent()->isLambda() && !isa<CXXDestructorDecl, CXXConstructorDecl>(md)) return;
    bool system = sm_.isInSystemHeader(f.getLocation());
    if (!system && (md == nullptr || md->isUserProvided())) {
      out_.push_back(&f);
      return;
    }
    const FunctionDecl* def = f.getDefinition();
    if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&f); ctor != nullptr && !system && ctor->isDefaultConstructor())
      implicitCtors_.push_back(ctor);
    if (const auto* ctor = dyn_cast<CXXConstructorDecl>(def != nullptr ? def : &f))
      for (const CXXCtorInitializer* init : ctor->inits()) walk(init->getInit());
    if (const auto* dtor = dyn_cast<CXXDestructorDecl>(&f)) members(*dtor->getParent());
    if (def != nullptr) walk(def->getBody());
  }

  // Fält och baser förstörs efter destruktorns kropp.
  void members(const CXXRecordDecl& rd) {
    if (!rd.hasDefinition()) return;
    for (const Subobject& o : subobjects(rd)) destroy(o.type());
  }

  void destroy(QualType t) {
    if (t.isNull() || t->isReferenceType()) return;
    t = ctx(t);
    if (const CXXRecordDecl* rd = t->getAsCXXRecordDecl(); rd != nullptr && rd->hasDefinition())
      if (const CXXDestructorDecl* d = rd->getDefinition()->getDestructor()) function(*d);
  }

  static QualType ctx(QualType t) {
    t = t.getCanonicalType();
    while (const auto* a = dyn_cast<ArrayType>(t.getTypePtr())) t = a->getElementType().getCanonicalType();
    return t;
  }

  void walk(const Stmt* s) {
    if (s == nullptr) return;
    if (const auto* c = dyn_cast<CallExpr>(s)) {
      if (const FunctionDecl* f = c->getDirectCallee()) function(*f);
    } else if (const auto* c = dyn_cast<CXXConstructExpr>(s)) {
      function(*c->getConstructor());
    } else if (const auto* c = dyn_cast<CXXInheritedCtorInitExpr>(s)) {
      // En ärvd konstruktor (`using Base::Base;`) anropar basens: std::optional
      // kopierar sitt värde så (_Optional_payload ärver _Optional_payload_base).
      function(*c->getConstructor());
    } else if (const auto* d = dyn_cast<CXXDeleteExpr>(s)) {
      destroy(d->getDestroyedType());
    } else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(s)) {
      if (const CXXDestructorDecl* d = b->getTemporary()->getDestructor()) function(*d);
    } else if (const auto* d = dyn_cast<CXXDefaultArgExpr>(s)) {
      if (!sm_.isInSystemHeader(d->getParam()->getLocation())) exprs_.push_back(d->getExpr());
      walk(d->getExpr());
    } else if (const auto* d = dyn_cast<CXXDefaultInitExpr>(s)) {
      if (!sm_.isInSystemHeader(d->getField()->getLocation())) exprs_.push_back(d->getExpr());
      walk(d->getExpr());
    } else if (const auto* l = dyn_cast<LambdaExpr>(s)) {
      walk(l->getBody());
    } else if (const auto* ds = dyn_cast<DeclStmt>(s)) {
      for (const Decl* d : ds->decls())
        if (const auto* vd = dyn_cast<VarDecl>(d); vd != nullptr && vd->hasLocalStorage()) destroy(vd->getType());
    }
    for (const Stmt* c : s->children()) walk(c);
  }

  const SourceManager& sm_;
  std::set<const FunctionDecl*> seen_;
  std::vector<const FunctionDecl*> out_;
  std::vector<const Expr*> exprs_;
  std::vector<const CXXConstructorDecl*> implicitCtors_;
};

class TypeRules {
 public:
  bool trustsFunction(const std::string& qualified) const { return trust_.trustsFunction(qualified); }
  const TrustList& trust() const { return trust_; }
  void assume(const std::string& what) { assumed_.insert(what); }
  // `type X`, med klassens alias som etikett när det finns ett (std::string).
  static std::string typeAssumption(const CXXRecordDecl& rd, const std::string& tmpl) {
    std::string cls = assumptionClass(rd, tmpl);
    return pork::withGroup("type " + tmpl, cls == tmpl ? "" : cls);
  }
  // STN-79: summaries/std.txt markerar funktionen med `calls`.
  bool callsNow(const std::string& qualified) const {
    return summaries_ != nullptr && summaries_->callsNow(qualified);
  }
  // STN-177: summaries/std.txt marks the function with `orders`.
  bool ordersBy(const std::string& qualified) const {
    return summaries_ != nullptr && summaries_->ordersBy(qualified);
  }
  // STN-189: summaries/std.txt marks the function with `reads`.
  bool readsThrough(const std::string& qualified) const {
    return summaries_ != nullptr && summaries_->readsThrough(qualified);
  }
  TypeRules(const ASTContext& ctx, const TrustList& trust, std::set<std::string>& assumed,
            const LoanSummaries* summaries = nullptr)
      : ctx_(ctx), policy_(ctx.getPrintingPolicy()), trust_(trust), assumed_(assumed), summaries_(summaries) {
    policy_.SuppressTagKeyword = true;  // "Holder", inte "struct Holder"
  }

  std::string typeName(QualType t) const { return t.getAsString(policy_); }

  // nullopt = värdetyp. Annars en (ev. tom) förklaring som läggs efter typnamnet.
  //
  // Värdetyper: heltal (inkl. bool och char), flyttal, enum, structar enligt
  // recordReason och betrodda typer. Inte volatile, pekare, referenser, arrayer.
  std::optional<std::string> whyNotValue(QualType t) {
    if (t.isNull()) return "";
    QualType c = t.getCanonicalType();
    if (c.isVolatileQualified()) return "";
    if (const auto* b = dyn_cast<BuiltinType>(c.getTypePtr()))
      // std::nullptr_t has one value and points at nothing.
      return (b->isInteger() || b->isFloatingPoint() || b->isNullPtrType()) ? std::nullopt
                                                                            : std::optional<std::string>("");
    if (c->isEnumeralType()) return std::nullopt;
    if (const CXXRecordDecl* rd = c->getAsCXXRecordDecl()) {
      if (auto r = recordReason(*rd)) return " (" + *r + ")";
      return std::nullopt;
    }
    return "";
  }

  bool isValueType(QualType t) { return !whyNotValue(t); }

  // a polymorphic class whose own object may be a local variable, a
  // temporary or a return value: its dynamic type is its static type, so its
  // calls are ordinary calls. It is an object type (STN-50) with a virtual
  // destructor or final, and every field, in it and its bases, is a value
  // type (no port or context reference). A copy stays rejected (STN-8), so
  // nothing is sliced.
  bool polymorphicValue(QualType t) {
    const CXXRecordDecl* rd = t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl();
    if (rd == nullptr || t.getCanonicalType().isVolatileQualified() || !rd->hasDefinition()) return false;
    rd = rd->getDefinition();
    if (!rd->isPolymorphic() || rd->isAbstract() || objectReason(*rd)) return false;
    const CXXDestructorDecl* d = rd->getDestructor();
    if (!rd->hasAttr<FinalAttr>() && (d == nullptr || !d->isVirtual())) return false;
    std::vector<const CXXRecordDecl*> todo{rd};
    while (!todo.empty()) {
      const CXXRecordDecl* c = todo.back();
      todo.pop_back();
      if (c->getASTContext().getSourceManager().isInSystemHeader(c->getLocation())) return false;
      for (const FieldDecl* f : c->fields())
        if (whyNotValue(f->getType())) return false;
      for (const CXXBaseSpecifier& b : c->bases()) {
        const CXXRecordDecl* base = b.getType()->getAsCXXRecordDecl();
        if (base == nullptr || !base->hasDefinition() || b.isVirtual()) return false;
        todo.push_back(base->getDefinition());
      }
    }
    return true;
  }

  // STN-190: std::future<T> (libstdc++ declares it in std).
  // libstdc++ declares wait() and valid() in its base std::__basic_future.
  static bool isFutureRecord(const CXXRecordDecl* rd) {
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rd);
    if (spec == nullptr) return false;
    std::string n = spec->getSpecializedTemplate()->getQualifiedNameAsString();
    return n == "std::future" || n == "std::__basic_future";
  }
  // STN-190: a type whose value may borrow (a pointer, a reference, a type
  // marked [[gsl::Pointer]] such as std::span or an iterator), also inside a
  // template argument or a field: the task would share what it borrows.
  bool borrows(QualType t, int depth = 0) {
    t = t.getCanonicalType();
    if (depth > 8 || t->isPointerType() || t->isReferenceType() || t->isMemberPointerType()) return true;
    if (const auto* a = t->getAsArrayTypeUnsafe()) return borrows(a->getElementType(), depth + 1);
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition()) return false;
    rd = rd->getDefinition();
    if (isGslPointerRecord(*rd)) return true;
    if (const auto* s = dyn_cast<ClassTemplateSpecializationDecl>(rd))
      for (QualType a : typeArguments(*s))  // a pack too: std::tuple<long*>
        if (borrows(a, depth + 1)) return true;
    if (!rd->getASTContext().getSourceManager().isInSystemHeader(rd->getLocation())) {
      for (const FieldDecl* f : rd->fields())
        if (borrows(f->getType(), depth + 1)) return true;
      for (const CXXBaseSpecifier& b : rd->bases())
        if (borrows(b.getType(), depth + 1)) return true;
    }
    return false;
  }
  static bool isFutureType(QualType t) { return isFutureRecord(t.getCanonicalType()->getAsCXXRecordDecl()); }

  // a closure whose every capture is a copy of a value type (no
  // reference, no `this`) and whose call operator is const (not mutable): it
  // owns its state like a struct of those values, so it is a value type
  // (`auto make_adder(int n) { return [n](int x) { return x + n; }; }`).
  bool valueClosure(const CXXRecordDecl& rd) {
    if (!rd.isLambda()) return false;
    for (const LambdaCapture& c : rd.captures())
      if (c.capturesThis() || c.capturesVLAType() || !c.capturesVariable() || c.getCaptureKind() != LCK_ByCopy)
        return false;
    for (const FieldDecl* f : rd.fields())
      if (f->getType()->isReferenceType() || whyNotValue(f->getType())) return false;
    const CXXMethodDecl* op = rd.getLambdaCallOperator();
    return op != nullptr && op->isConst();
  }

  // a closure whose captures are references or copies of values,
  // with a const call operator, and at least one reference.
  bool borrowingClosure(const CXXRecordDecl& rd) {
    if (!rd.isLambda() || valueClosure(rd)) return false;
    for (const LambdaCapture& c : rd.captures())
      if (c.capturesThis() || c.capturesVLAType() || !c.capturesVariable()) return false;
    for (const FieldDecl* f : rd.fields())
      if (whyNotValue(f->getType().getNonReferenceType())) return false;
    const CXXMethodDecl* op = rd.getLambdaCallOperator();
    return op != nullptr && op->isConst();
  }

  // a polymorphic base B that a std::unique_ptr<B> may own: a virtual
  // destructor (delete through B is defined, [expr.delete]/3), no virtual
  // bases, not in a system header, every field in it and its bases a value
  // type. B may be abstract. What the pointer owns is a class D made by
  // make_unique<D> and converted to unique_ptr<B>; that conversion requires D
  // to be a polymorphic value (polymorphicValue, checked in LocalCheck).
  bool polymorphicBase(QualType t) {
    const CXXRecordDecl* rd = t.getCanonicalType()->getAsCXXRecordDecl();
    if (rd == nullptr || t.getCanonicalType().isVolatileQualified() || !rd->hasDefinition()) return false;
    rd = rd->getDefinition();
    const CXXDestructorDecl* d = rd->getDestructor();
    if (!rd->isPolymorphic() || d == nullptr || !d->isVirtual()) return false;
    std::vector<const CXXRecordDecl*> todo{rd};
    while (!todo.empty()) {
      const CXXRecordDecl* c = todo.back();
      todo.pop_back();
      if (c->getASTContext().getSourceManager().isInSystemHeader(c->getLocation())) return false;
      for (const FieldDecl* f : c->fields())
        if (whyNotValue(f->getType())) return false;
      for (const CXXBaseSpecifier& b : c->bases()) {
        const CXXRecordDecl* base = b.getType()->getAsCXXRecordDecl();
        if (base == nullptr || !base->hasDefinition() || b.isVirtual()) return false;
        todo.push_back(base->getDefinition());
      }
    }
    return true;
  }

  // Lånar resultatet av ett std-anrop bara objektet (eller första argumentet
  // för en fri funktion)? Enligt std-sammanfattningarna (summaries/std.txt):
  // effekterna access, writeAccess och insert. Utan sammanfattningar: nej.
  // STN-74: tar anropet en position eller ett intervall (summaries/std.txt)?
  std::pair<bool, bool> positionArgs(const FunctionDecl& fd) const {
    if (summaries_ == nullptr) return {false, false};
    LoanRule rule = libraryRule(*summaries_, &fd);
    return {rule.position, rule.range};
  }

  // STN-37/78: std.txt säger att anropet inte skriver (reads, access). En
  // saknad rad = okänt = skriver (strängare, aldrig osunt).
  bool libraryReads(const FunctionDecl& fd) const {
    if (summaries_ == nullptr) return false;
    LoanRule rule = libraryRule(*summaries_, &fd);
    if (rule.origin.empty()) return false;
    if (rule.effect == LoanEffect::reads || rule.effect == LoanEffect::access) return true;
    // STN-142: en metod som ger *this (std::back_insert_iterator::operator*)
    // ändrar inget; std::move och std::forward (fria) följer STN-57.
    const auto* md = dyn_cast<CXXMethodDecl>(&fd);
    return rule.effect == LoanEffect::identity && md != nullptr && md->isInstance();
  }

  // STN-133: `m[k]` på std::map/unordered_map: en icke-const std-metod som
  // ger T& in i objektet och som std.txt säger sätter in (insert).
  // std::flat_map (writeAccess: the insert moves the elements, so the loan
  // model ends every loan into the object).
  bool libraryInsertingAccessor(const FunctionDecl& fd) const {
    const auto* md = dyn_cast<CXXMethodDecl>(&fd);
    if (summaries_ == nullptr || md == nullptr || !md->isInstance() || md->isConst() ||
        !md->getReturnType()->isLValueReferenceType() ||
        !md->getASTContext().getSourceManager().isInSystemHeader(md->getLocation()))
      return false;
    LoanRule rule = libraryRule(*summaries_, &fd);
    return !rule.origin.empty() && (rule.effect == LoanEffect::insert || rule.effect == LoanEffect::writeAccess);
  }

  // STN-134: resultatet håller argumenten själva (back_inserter).
  bool libraryHoldsWhole(const FunctionDecl& fd) const {
    if (summaries_ == nullptr) return false;
    LoanRule rule = libraryRule(*summaries_, &fd);
    return !rule.origin.empty() && rule.holdsWhole;
  }

  // STN-39: argument nummer k (utan objektet) är början eller
  // slutet av ett intervall i std.txt (interval(i,j)).
  bool libraryIntervalArg(const FunctionDecl& fd, unsigned k) const {
    if (summaries_ == nullptr) return false;
    LoanRule rule = libraryRule(*summaries_, &fd);
    for (const auto& [i, j] : rule.intervals)
      if (i == k || j == k) return true;
    return false;
  }

  // STN-191: arguments i and j (without the object) are a range [first, last)
  // in std.txt (interval(i,j)).
  bool libraryInterval(const FunctionDecl& fd, unsigned i, unsigned j) const {
    if (summaries_ == nullptr) return false;
    LoanRule rule = libraryRule(*summaries_, &fd);
    for (const auto& [x, y] : rule.intervals)
      if (x == i && y == j) return true;
    return false;
  }

  // STN-101: std.txt säger att anropet ger objektet ett bestämt värde (clear).
  bool libraryResets(const FunctionDecl& fd) const {
    if (summaries_ == nullptr) return false;
    LoanRule rule = libraryRule(*summaries_, &fd);
    return !rule.origin.empty() && rule.resets;
  }

  bool borrowsOnlyFirst(const FunctionDecl& fd) const {
    if (summaries_ == nullptr) return false;
    LoanEffect e = libraryRule(*summaries_, &fd).effect;
    return e == LoanEffect::access || e == LoanEffect::writeAccess || e == LoanEffect::insert;
  }

  // STN-75: en ägd array, inbäddad lagring med storlek känd vid
  // kompileringen. Elementen är värden utan egen kod vid kopiering och
  // destruktion (skalär, enum, trivialt kopierbar värdestruct) eller själva
  // ägda arrayer. Arrayen som helhet är fortfarande ingen värdetyp (den kan
  // inte kopieras eller returneras); se Checker::ownedArrayBase för var den
  // får användas. nullopt = ägd array, annars en förklaring efter typnamnet.
  std::optional<std::string> whyNotOwnedArray(QualType t) {
    const auto* array = ctx_.getAsConstantArrayType(t);
    if (array == nullptr) return "";
    if (array->getSize().isZero()) return " (array of length 0)";
    QualType element = array->getElementType();
    if (element->isConstantArrayType()) return whyNotOwnedArray(element);
    if (auto w = whyNotValue(element)) return " (element type " + typeName(element) + *w + ")";
    // std::unique_ptr and std::shared_ptr own the only code they run
    // (moves and the destructor); the loan model follows them as elements
    // c[*], as in a std::array.
    if (!element.isTriviallyCopyableType(ctx_) && !isElementOwner(element))
      return " (element type " + typeName(element) + " is not trivially copyable)";
    return std::nullopt;
  }

  static bool isElementOwner(QualType t) {
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr) return false;
    std::string name = rd->getQualifiedNameAsString();
    return name == "std::unique_ptr" || name == "std::shared_ptr";
  }

  bool isOwnedArray(QualType t) { return t->isConstantArrayType() && !whyNotOwnedArray(t); }

  // Fältets typ som förklaring: en array prövas som ägd array.
  std::optional<std::string> whyNotFieldType(QualType t) {
    return t->isConstantArrayType() ? whyNotOwnedArray(t) : whyNotValue(t);
  }

  // Lånevärde: en typ som vore en värdetyp om den inte bar lån. Lånen
  // kontrolleras av lånemodellen (STN-62, alltid på), så reglerna behandlar
  // lånevärdet som ett värde:
  //  - pekare till en objekttyp,
  //  - std-typer som clang märker [[gsl::Pointer]] (iteratorer, span, string_view),
  //  - klassmallar i std som inte äger ([[gsl::Owner]]) och är betrodda eller
  //    har trivial destruktor (std::pair), med värden eller lånevärden som
  //    typargument och minst ett lånevärde.
  // En behållare av lånevärden (vector<int*>) är inget lånevärde här; som
  // argument till en betrodd std-mall godtas observerande pekare ändå
  // (STN-160, templateArgReason), och lånemodellen följer lån som lagras
  // genom anrop (push_back(&x), insertsArguments i summaries/std.txt).
  bool isLoanValue(QualType t) {
    if (t.isNull()) return false;
    QualType c = t.getCanonicalType();
    if (c.isVolatileQualified() || c->isReferenceType()) return false;
    // STN-71: std::initializer_list<T> pekar på en temporär array; ett
    // lånevärde av en värdetyp T, oavsett trust-fil. T får själv vara en
    // sådan lista: de inre arrayerna lever lika länge som den yttre.
    if (auto element = initializerListElement(c))
      return isValueType(*element) || (initializerListElement(*element) && isLoanValue(*element));
    if (c->isPointerType()) {
      QualType p = c->getPointeeType();
      if (opaqueClass(p) && p.isConstQualified() && !p.isVolatileQualified()) return true;  // STN-181
      return !p->isFunctionType() && !p->isVoidType() && !whyNotObject(p);
    }
    const CXXRecordDecl* rd = c->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition()) return false;
    // STN-173: en egen vytyp (`view U S`) är ett
    // lånevärde som S.
    if (!ctx_.getSourceManager().isInSystemHeader(rd->getLocation())) return viewOf(*rd, trust_).has_value();
    if (isGslPointerRecord(*rd)) return true;
    // STN-39: from_chars_result och to_chars_result, ett lånevärde
    // som pair<iterator, bool>: ptr lånar intervallets objekt, ec är ett värde.
    if (std::string n = rd->getQualifiedNameAsString(); n == "std::from_chars_result" || n == "std::to_chars_result")
      return true;
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd);
    if (spec == nullptr || isGslOwnerRecord(*rd)) return false;
    // Betrodd, eller utan något att äga: trivial destruktor (std::pair av en
    // iterator och en bool).
    std::string tmpl = withoutTemplateArgs(spec->getSpecializedTemplate()->getQualifiedNameAsString());
    if (sharedOwnership(tmpl)) return false;  // STN-88
    bool trusted = trust_.types.contains(tmpl);
    if (!trusted && !rd->getDefinition()->hasTrivialDestructor()) return false;
    bool loan = false;
    for (QualType a : typeArguments(*spec)) {
      if (isValueType(a)) continue;
      if (!isLoanValue(a)) return false;
      loan = true;
    }
    if (loan && trusted) assumed_.insert(typeAssumption(*rd, tmpl));
    return loan;
  }

  // Värde eller lånevärde.
  bool isValueOrLoan(QualType t) { return isValueType(t) || isLoanValue(t); }

  // STN-160: en observerande pekare (STN-112) till en icke-polymorf typ, som
  // element i en betrodd std-mall eller som range-for-variabel över en sådan.
  bool observingPointer(QualType t) {
    if (t.isNull() || !t->isPointerType() || !isLoanValue(t)) return false;
    const CXXRecordDecl* rd = t->getPointeeType()->getAsCXXRecordDecl();
    return rd == nullptr || !rd->hasDefinition() || !rd->getDefinition()->isPolymorphic();
  }

  // STN-123: en skrivbar vy, en typ vars const är grunt. En pekare till ett
  // icke-const objekt (inte void); en std-typ med en publik const-metod som ger icke-const
  // T&/T* eller en skrivbar vy som värde (std::span<T>, iteratorer över
  // icke-const element; inte span<const T> eller string_view), eller ett
  // publikt fält som är en; en egen klass med ett fält eller en bas som är en.
  // Referensfält räknas inte: de är kontextreferenser (STN-53).
  bool writableView(QualType t) {
    if (t.isNull()) return false;
    const Type* key = t.getCanonicalType().getUnqualifiedType().getTypePtr();
    if (auto it = writableViews_.find(key); it != writableViews_.end()) return it->second;
    std::set<const Type*> seen;
    bool w = writableView(t, seen);
    writableViews_[key] = w;
    return w;
  }

 private:
  bool writableView(QualType t, std::set<const Type*>& seen) {
    if (t.isNull()) return false;
    QualType c = t.getCanonicalType().getUnqualifiedType();
    if (c->isReferenceType()) return false;
    // void* ger ingen skrivåtkomst utan en cast (som Stone avvisar):
    // `QualType::getAsOpaquePtr() const`.
    if (c->isPointerType()) {
      QualType p = c->getPointeeType();
      return !p.isConstQualified() && !p->isFunctionType() && !p->isVoidType();
    }
    if (const ArrayType* a = ctx_.getAsArrayType(c)) return writableView(a->getElementType(), seen);
    const CXXRecordDecl* rd = c->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition()) return false;
    rd = rd->getDefinition();
    if (!seen.insert(c.getTypePtr()).second) return false;
    bool system = ctx_.getSourceManager().isInSystemHeader(rd->getLocation());
    // En biblioteksklass: bara dess publika gränssnitt räknas, inte privata
    // pekarfält. En klass i projektet granskas på sina fält (STN-4).
    std::string name = rd->getQualifiedNameAsString();
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
      name = spec->getSpecializedTemplate()->getQualifiedNameAsString();
    if (system) {
      // Bara det publika gränssnittet: libstdc++:s interna fält och metoder
      // (`_M_data()` i basic_string) är inte åtkomliga för användaren.
      for (const CXXMethodDecl* m : rd->methods()) {
        if (m->isStatic() || !m->isConst() || m->getAccess() != AS_public) continue;
        // Reserverade namn är implementationens (`_M_const_cast()` i
        // libstdc++:s const_iterator för map/set ger en icke-const iterator).
        if (const IdentifierInfo* id = m->getIdentifier(); id != nullptr && id->getName().starts_with("_")) continue;
        QualType r = m->getReturnType();
        // Genom const T&/const T* nås ett const-objekt, som reglerna granskar
        // där det används; bara ett värde är ett nytt, icke-const objekt.
        if (r->isReferenceType() || r->isPointerType()) {
          QualType p = r->getPointeeType();
          if (p->isFunctionType() || p->isVoidType()) continue;
          if (!p.isConstQualified()) return true;
        } else if (writableView(r, seen)) {
          return true;
        }
      }
      for (const FieldDecl* f : rd->fields())
        if (f->getAccess() == AS_public && !f->getName().starts_with("_") && !f->getType()->isReferenceType() &&
            writableView(f->getType(), seen))
          return true;
      return false;
    }
    for (const FieldDecl* f : rd->fields())
      if (!f->getType()->isReferenceType() && writableView(f->getType(), seen)) return true;
    for (const CXXBaseSpecifier& b : rd->bases())
      if (writableView(b.getType(), seen)) return true;
    return false;
  }
  std::map<const Type*, bool> writableViews_;

 public:

  // STN-71: elementet i en initializer_list-parameter: en värdetyp, eller en
  // initializer_list av sådana (nästlade listor).
  std::optional<std::string> whyNotListElement(QualType t) {
    if (auto inner = initializerListElement(t)) return whyNotListElement(*inner);
    return whyNotValue(t);
  }

  // Elementtypen T om t är std::initializer_list<T>.
  static std::optional<QualType> initializerListElement(QualType t) {
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
        t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
    if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::initializer_list")
      return std::nullopt;
    return spec->getTemplateArgs()[0].getAsType();
  }

  static bool isGslPointerRecord(const CXXRecordDecl& rd) {
    if (rd.hasAttr<PointerAttr>() || isStdIteratorWrapper(rd)) return true;
    // libstdc++'s flat_map iterator, as in the loan model.
    if (const auto* outer = dyn_cast<CXXRecordDecl>(rd.getDeclContext());
        rd.getName() == "_Iterator" && outer != nullptr && outer->getName() == "_Flat_map_impl" &&
        outer->isInStdNamespace() && rd.getASTContext().getSourceManager().isInSystemHeader(rd.getLocation()))
      return true;
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&rd);
    return spec != nullptr && spec->getSpecializedTemplate()->getTemplatedDecl()->hasAttr<PointerAttr>();
  }
  static bool isGslOwnerRecord(const CXXRecordDecl& rd) {
    if (rd.hasAttr<OwnerAttr>()) return true;
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&rd);
    return spec != nullptr && spec->getSpecializedTemplate()->getTemplatedDecl()->hasAttr<OwnerAttr>();
  }

  // Gränssnitt: en klass utan datafält, vars baser också är gränssnitt, med
  // minst en virtuell funktion. En referens till ett gränssnitt är en port:
  // det finns inget i den som analysen kan se eller ändra direkt.
  bool isInterface(const CXXRecordDecl& decl) const {
    const CXXRecordDecl* rd = decl.getDefinition();
    if (rd == nullptr || !rd->isPolymorphic() || rd->isUnion() || rd->getNumVBases() != 0) return false;
    if (!rd->fields().empty()) return false;
    for (const CXXBaseSpecifier& b : rd->bases()) {
      const CXXRecordDecl* base = b.getType()->getAsCXXRecordDecl();
      if (base == nullptr || !isInterface(*base)) return false;
    }
    return true;
  }

  // Portreferens: I& eller const I& där I är ett gränssnitt.
  bool isPortReference(QualType t) const {
    const auto* ref = t->getAs<LValueReferenceType>();
    if (ref == nullptr) return false;
    const CXXRecordDecl* rd = ref->getPointeeType()->getAsCXXRecordDecl();
    return rd != nullptr && isInterface(*rd);
  }

  // A field `std::array<std::reference_wrapper<I>, N>` where I is an
  // interface: N port references chosen by index (`states_[i].get()`). Each
  // element is a port as `I&` is; the elements are not rebound outside the
  // constructor (reference_wrapper's operator= is no allowed call).
  bool isPortArray(QualType t) const {
    QualType target = portArrayTarget(t);
    const CXXRecordDecl* rd = target.isNull() ? nullptr : target->getAsCXXRecordDecl();
    return rd != nullptr && isInterface(*rd);
  }

  // Objekttyp: får vara *this och stå bakom en referens, men inte kopieras
  // (en polymorf klass skulle skäras av). En värdetyp är också en objekttyp.
  // Utöver värdetyperna: polymorfa klasser och klasser med baser, där
  // baserna är objekttyper och fälten värdetyper eller portreferenser.
  std::optional<std::string> objectReason(const CXXRecordDecl& decl) {
    auto valueReason = recordReason(decl);
    if (!valueReason) return std::nullopt;
    // A cycle back to a class whose answer is being worked out (`struct S {
    // std::atomic<S*> n; }`: the reason for the template argument S* asks
    // whether S is an object type): assumed, as in structuralRecordReason.
    // The outer call gives the answer.
    const auto* key = decl.getCanonicalDecl();
    if (!objectInProgress_.insert(key).second) return std::nullopt;
    struct Leave {
      std::set<const CXXRecordDecl*>& s;
      const CXXRecordDecl* k;
      ~Leave() { s.erase(k); }
    } leave{objectInProgress_, key};
    // STN-170: en ström bakom en referens (`std::istream&`): skälet säger vad
    // som gäller för strömmar, inte att typen har virtuella baser.
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&decl);
        spec != nullptr && streamTemplate(spec->getSpecializedTemplate()->getQualifiedNameAsString()))
      return valueReason;
    // STN-88: inte heller en objekttyp bakom en referens.
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&decl);
        spec != nullptr && sharedOwnership(spec->getSpecializedTemplate()->getQualifiedNameAsString()))
      return valueReason;
    std::string name = recordName(decl);
    const CXXRecordDecl* rd = decl.getDefinition();
    if (rd == nullptr) return name + " is incomplete";
    if (rd->isLambda()) return "lambda closure type";
    if (rd->isUnion()) return name + " is a union";
    if (rd->getNumVBases() != 0) return name + " has virtual base classes";
    // Samma bas med fält två gånger (D : L, R med L : B och R : B): två
    // B-delobjekt som lånemodellens vägar inte skiljer åt (d.L::v och d.R::v
    // blir båda d.v).
    if (auto twice = repeatedBase(*rd)) return name + " has base " + *twice + " more than once";
    for (const Subobject& o : subobjects(*rd)) {
      if (o.base != nullptr) {
        const CXXRecordDecl* base = o.type()->getAsCXXRecordDecl();
        if (base == nullptr) return name + " has a dependent base class";
        // [locale.facet]: std::locale::facet and the library's facets
        // (std::numpunct<char>) hold the reference count of the locales that
        // use the facet and caches, all private to std and read and written
        // only by the library's locale code. A facet of the
        // program's own (`struct yes_no : std::numpunct<char>`) is judged by
        // its own members; the calls into std are checked as calls.
        if (localeFacet(*base)) continue;
        if (auto r = objectReason(*base)) return name + " has base " + recordName(*base) + " (" + *r + ")";
        continue;
      }
      const FieldDecl* f = o.field;
      std::string field = "field '" + f->getNameAsString() + "' of " + name;
      if (f->isMutable()) return field + " is mutable";
      if (isPortReference(f->getType())) continue;
      if (isPortArray(f->getType())) continue;
      if (isContextReference(f->getType())) continue;
      // STN-106: ett ägande fält bara i en värdetyp (då godtogs klassen ovan),
      // inte i en objekttyp som inte är en värdetyp (en polymorf klass).
      if (f->getType()->isPointerType()) {
        if (auto w = whyNotOwningField(*f, *rd)) {
          // what stops the field as observing (STN-172: the target is
          // no object type, a graph, ...) comes first. STN-106 (why it does
          // not own) when that says nothing, or when the class deletes a
          // non-const T* field: then it tries to own it (RAII), and that is
          // what to fix.
          if (owning_.problem(*f) != std::nullopt)
            if (auto ow = whyNotObservingField(*f, *rd))
              return field + " has type " + typeName(f->getType()) +
                     (ow->empty() || ownershipAttempt(*f, *rd) ? *w : *ow);
          if (owning_.problem(*f) == std::nullopt)
            return field + " has type " + typeName(f->getType()) + *w;
        }
        return valueReason;  // klassen är ingen värdetyp av ett annat skäl
      }
      if (auto w = whyNotFieldType(f->getType())) return field + " has type " + typeName(f->getType()) + *w;
    }
    // Två referensfält som kan peka på samma sak: skrivningar genom det ena
    // ändrar det andra, och det går inte att se i klassen.
    std::vector<HiddenRef> refs = hiddenRefs(ctx_.getCanonicalTagType(rd));
    for (std::size_t i = 0; i < refs.size(); ++i)
      for (std::size_t j = i + 1; j < refs.size(); ++j)
        if (reaches(refs[i].type, refs[j].type) || reaches(refs[j].type, refs[i].type))
          return name + " has reference fields '" + refs[i].field->getNameAsString() + "' and '" +
                 refs[j].field->getNameAsString() + "' that may refer to the same object";
    if (auto what = userProvidedSpecialMember(*rd)) return name + " has a user-provided " + *what;
    return std::nullopt;
  }

  // STN-179: the fields that keep a class from being an object type, when
  // they are all that does: every field (of the class and of its bases) that
  // is not a value type or an object type's port or context reference, and
  // every mutable field. nullopt when something else keeps it from being one
  // (a virtual base, a union class, a base twice, two reference fields that
  // may be one object), or when there are no such fields.
  std::optional<std::set<const FieldDecl*>> badFieldsOnly(const CXXRecordDecl& decl) {
    std::set<const FieldDecl*> bad;
    if (!collectBadFields(decl, bad) || bad.empty()) return std::nullopt;
    return bad;
  }

  // STN-179 (condition 5): a thread or lock type in the class, also deeper in
  // a field, says that the object is shared between threads.
  bool reachesConcurrency(QualType t) {
    std::set<const Type*> seen;
    return reachesConcurrency(t, seen);
  }

 private:
  bool collectBadFields(const CXXRecordDecl& decl, std::set<const FieldDecl*>& bad) {
    const CXXRecordDecl* rd = decl.getDefinition();
    if (rd == nullptr || rd->isLambda() || rd->isUnion() || rd->getNumVBases() != 0) return false;
    if (ctx_.getSourceManager().isInSystemHeader(rd->getLocation())) return false;
    if (repeatedBase(*rd)) return false;
    // Without the bad fields the class is at most an object type when it is
    // polymorphic or has port or context references: then owning and
    // observing pointer fields (parts of a value type, STN-106, STN-172) are
    // bad fields too.
    bool valueShape = !rd->isPolymorphic();
    for (const FieldDecl* f : rd->fields())
      if (isPortReference(f->getType()) || isPortArray(f->getType()) || isContextReference(f->getType()))
        valueShape = false;
    for (const Subobject& o : subobjects(*rd)) {
      if (o.base != nullptr) {
        const CXXRecordDecl* base = o.type()->getAsCXXRecordDecl();
        if (base == nullptr || o.base->isVirtual()) return false;
        if (!objectReason(*base)) continue;
        if (!collectBadFields(*base, bad)) return false;
        continue;
      }
      const FieldDecl* f = o.field;
      if (!fieldFits(*f, *rd, valueShape)) bad.insert(f);
    }
    std::vector<HiddenRef> refs = hiddenRefs(ctx_.getCanonicalTagType(rd));
    for (std::size_t i = 0; i < refs.size(); ++i)
      for (std::size_t j = i + 1; j < refs.size(); ++j)
        if (reaches(refs[i].type, refs[j].type) || reaches(refs[j].type, refs[i].type)) return false;
    return true;
  }

  // A field as objectReason and structuralRecordReason accept it.
  bool fieldFits(const FieldDecl& f, const CXXRecordDecl& rd, bool valueShape) {
    if (f.isMutable()) return false;
    QualType t = f.getType();
    if (isPortReference(t) || isPortArray(t) || isContextReference(t)) return true;
    if (t->isPointerType()) {
      if (!valueShape) return false;
      if (!whyNotOwningField(f, rd)) return true;
      if (owning_.problem(f) == std::nullopt) return false;
      return !whyNotObservingField(f, rd);
    }
    if (t->isReferenceType()) return t->isLValueReferenceType() && valueShape && !whyNotReferenceField(t, rd);
    return !whyNotFieldType(t);
  }

  bool reachesConcurrency(QualType t, std::set<const Type*>& seen) {
    if (t.isNull()) return false;
    QualType c = t.getNonReferenceType().getCanonicalType().getUnqualifiedType();
    while (c->isPointerType() || c->isArrayType())
      c = (c->isPointerType() ? c->getPointeeType() : QualType(c->getArrayElementTypeNoTypeQual(), 0))
              .getCanonicalType()
              .getUnqualifiedType();
    if (!seen.insert(c.getTypePtr()).second) return false;
    const CXXRecordDecl* rd = c->getAsCXXRecordDecl();
    if (rd == nullptr || (rd = rd->getDefinition()) == nullptr) return false;
    std::string name = rd->getQualifiedNameAsString();
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd)) {
      name = spec->getSpecializedTemplate()->getQualifiedNameAsString();
      for (QualType a : typeArguments(*spec))  // a pack too: std::tuple<std::mutex, int>
        if (reachesConcurrency(a, seen)) return true;
    }
    static const char* const kConcurrency[] = {
        "std::mutex", "std::recursive_mutex", "std::timed_mutex", "std::recursive_timed_mutex",
        "std::shared_mutex", "std::shared_timed_mutex", "std::atomic", "std::atomic_flag", "std::atomic_ref",
        "std::thread", "std::jthread", "std::condition_variable", "std::condition_variable_any", "std::future",
        "std::shared_future", "std::promise", "std::packaged_task", "std::counting_semaphore", "std::latch",
        "std::barrier", "std::stop_source", "std::stop_token", "std::lock_guard", "std::unique_lock",
        "std::scoped_lock", "std::shared_lock"};
    for (const char* n : kConcurrency)
      if (name == n) return true;
    if (name.starts_with("std::__") || name.find("::__") != std::string::npos) return false;
    if (ctx_.getSourceManager().isInSystemHeader(rd->getLocation())) {
      // A library class: its private fields are the library's (std::vector's
      // pointers); only the types it names above and its arguments count.
      return false;
    }
    for (const Subobject& o : subobjects(*rd))
      if (reachesConcurrency(o.type(), seen)) return true;
    return false;
  }

 public:
  // Når ett objekt av typen en port? Ett gränssnitt, eller en objekttyp med
  // en portreferens (i sig eller i en bas). Värdetyper gör det aldrig.
  // `asObject`: objektet i ett anrop som inte dispatchar; då körs klassens
  // egen kropp och bara portfälten räknas. Ett final-gränssnitt är ingen port
  // (alla anrop på det avgörs statiskt).
  bool reachesPort(QualType t, bool asObject = false) {
    t = t.getNonReferenceType();
    if (t->isPointerType()) t = t->getPointeeType();  // this
    const CXXRecordDecl* rd = t.getCanonicalType()->getAsCXXRecordDecl();
    if (rd == nullptr || (rd = rd->getDefinition()) == nullptr) return false;
    if (!asObject && isInterface(*rd) && !rd->hasAttr<FinalAttr>()) return true;
    for (const CXXBaseSpecifier& b : rd->bases())
      if (reachesPort(b.getType(), true)) return true;
    for (const FieldDecl* f : rd->fields())
      if (isPortReference(f->getType()) || isPortArray(f->getType())) return true;
    return false;
  }

  // Kanoniskt typnamn, samma i alla TU:er.
  static std::string typeKey(QualType t) {
    return t.getNonReferenceType().getCanonicalType().getUnqualifiedType().getAsString();
  }

  // Typerna ett objekt av typen kan innehålla (som reaches, men som mängd).
  void reachSet(QualType a, std::set<std::string>& out) {
    a = a.getNonReferenceType().getCanonicalType().getUnqualifiedType();
    if (!out.insert(typeKey(a)).second) return;
    const CXXRecordDecl* rd = a->getAsCXXRecordDecl();
    if (rd == nullptr || (rd = rd->getDefinition()) == nullptr) return;
    for (const CXXBaseSpecifier& b : rd->bases()) reachSet(b.getType(), out);
    for (const FieldDecl* f : rd->fields())
      if (!f->getType()->isReferenceType()) reachSet(f->getType(), out);
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
      for (QualType arg : typeArguments(*spec)) reachSet(arg, out);
  }

  // Kontextreferens: ett fält T& eller const T& där T är en värdetyp
  // (`Context& game_`). Ett dolt referensargument till varje metod: anroparen
  // ser det inte, så aliasregeln (hiddenAlias) gäller vid varje anrop.
  bool isContextReference(QualType t) {
    const auto* ref = t->getAs<LValueReferenceType>();
    return ref != nullptr && !ref->getPointeeType().isVolatileQualified() && isValueType(ref->getPointeeType());
  }

  struct HiddenRef {
    const FieldDecl* field;
    QualType type;  // T, kanoniskt utan const
    bool isConst;
  };

  // Kontextreferenserna i en objekttyp, även i baserna och i fält som är
  // objekt (`struct HW { View w; }` med `int& r_` i View).
  std::vector<HiddenRef> hiddenRefs(QualType t) {
    std::set<const Type*> seen;
    return hiddenRefs(t, seen);
  }
  std::vector<HiddenRef> hiddenRefs(QualType t, std::set<const Type*>& seen) {
    std::vector<HiddenRef> out;
    t = t.getNonReferenceType();
    if (t->isPointerType()) t = t->getPointeeType();  // this
    const CXXRecordDecl* rd = t.getCanonicalType()->getAsCXXRecordDecl();
    if (rd == nullptr || (rd = rd->getDefinition()) == nullptr) return out;
    if (!seen.insert(t.getCanonicalType().getUnqualifiedType().getTypePtr()).second) return out;
    for (const CXXBaseSpecifier& b : rd->bases())
      for (const HiddenRef& h : hiddenRefs(b.getType(), seen)) out.push_back(h);
    for (const FieldDecl* f : rd->fields()) {
      QualType ft = f->getType();
      if (isContextReference(ft)) {
        QualType p = ft->getPointeeType();
        out.push_back({f, p.getCanonicalType().getUnqualifiedType(), p.isConstQualified()});
      } else if (!ft->isReferenceType()) {
        if (const ArrayType* a = ctx_.getAsArrayType(ft)) ft = a->getElementType();
        if (ft->getAsCXXRecordDecl() != nullptr)
          for (const HiddenRef& h : hiddenRefs(ft, seen)) out.push_back(h);
      }
    }
    return out;
  }

  // Kan ett objekt av typen `a` innehålla ett objekt av typen `target`
  // (samma typ, ett fält, en bas eller ett typargument, transitivt)?
  bool reaches(QualType a, QualType target) {
    std::set<const Type*> seen;  // rekursiva typer (STN-63)
    return reaches(a, target, seen);
  }
  bool reaches(QualType a, QualType target, std::set<const Type*>& seen) {
    a = a.getNonReferenceType().getCanonicalType().getUnqualifiedType();
    target = target.getCanonicalType().getUnqualifiedType();
    if (a == target) return true;
    if (!seen.insert(a.getTypePtr()).second) return false;
    const CXXRecordDecl* rd = a->getAsCXXRecordDecl();
    if (rd == nullptr || (rd = rd->getDefinition()) == nullptr) return false;
    for (const CXXBaseSpecifier& b : rd->bases())
      if (reaches(b.getType(), target, seen)) return true;
    for (const FieldDecl* f : rd->fields())
      if (!f->getType()->isReferenceType() && reaches(f->getType(), target, seen)) return true;
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
      for (QualType arg : typeArguments(*spec))
        if (reaches(arg, target, seen)) return true;
    return false;
  }

  // Typen bakom en referens eller *this: värde- eller objekttyp.
  std::optional<std::string> whyNotObject(QualType t) {
    if (const CXXRecordDecl* rd = t.getCanonicalType()->getAsCXXRecordDecl();
        rd != nullptr && !t.getCanonicalType().isVolatileQualified()) {
      if (auto r = objectReason(*rd)) return " (" + *r + ")";
      return std::nullopt;
    }
    return whyNotValue(t);
  }

  // En struct är en värdetyp om en kopia är en kopia av värden och inget i
  // den kan peka ut annat minne:
  //  - betrodd klasstemplate (`type std::optional` i trust-filen) där alla
  //    typargument är värdetyper, eller
  //  - ingen union/lambda, inga basklasser eller virtuella funktioner, inga
  //    mutable-fält, alla fält värdetyper, och antingen trivialt kopierbar
  //    eller utan egna kopierings-/flytt-/destruktorfunktioner (då är en
  //    kopia en medlemsvis kopia av värden).
  //  - rekursiv via betrodda typer (STN-63, `struct Node { std::vector<Node>
  //    kids; }`): en värdetyp om den är det under antagandet att den är det
  //    (koinduktivt). Utan skyddet går whyNotValue/recordReason runt i oändlighet.
  std::optional<std::string> recordReason(const CXXRecordDecl& decl) {
    std::optional<std::string> why = structuralRecordReason(decl);
    if (!why) return why;
    // En obetrodd std-mall: dess interna fält (`_M_t`) säger inget för
    // användaren. Domen är densamma, bara skälet pekar på trust-filen.
    if (std::optional<std::string> tmpl = untrustedStdTemplate(decl)) {
      if (threadName(*tmpl)) return *tmpl == "std::future" ? why : std::string(threadsNotSupported);
      // Strömmar: en trust-rad hjälper inte (STN-170 godtar bara de tre
      // standardströmmarna och en std::ostream&-parameter), så tipset pekar dit.
      if (streamTemplate(*tmpl))
        return recordName(decl) +
               " is not supported here: output goes to std::cout, std::cerr, std::clog, a std::ostream& parameter "
               "or a local std::ofstream or std::ostringstream (STN-170); input comes from std::cin, a "
               "std::istream& parameter or a local std::ifstream or std::istringstream (STN-171)";
      // A trust line helps only when the template arguments are value types:
      // otherwise the reason after it is the argument, so say that now.
      for (const TemplateArgument& arg : cast<ClassTemplateSpecializationDecl>(decl).getTemplateArgs().asArray())
        if (auto r = templateArgReason(arg, recordName(decl))) return r;
      return recordName(decl) + " is not a trusted type (add 'type " + *tmpl + "' to a trust file)";
    }
    return why;
  }

  // Mallnamnet för en specialisering av en publik std-mall i en systemheader
  // som inte står i trust-filen (och inte har en egen regel: STN-71, STN-88).
  std::optional<std::string> untrustedStdTemplate(const CXXRecordDecl& decl) const {
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&decl);
    if (spec == nullptr) return std::nullopt;
    if (!decl.getASTContext().getSourceManager().isInSystemHeader(decl.getLocation())) return std::nullopt;
    std::string tmpl = withoutTemplateArgs(spec->getSpecializedTemplate()->getQualifiedNameAsString());
    if (!tmpl.starts_with("std::") || tmpl.find("::_") != std::string::npos) return std::nullopt;
    if (trust_.types.contains(tmpl) || tmpl == "std::initializer_list" || sharedOwnership(tmpl)) return std::nullopt;
    return tmpl;
  }

  // STN-88: why std::shared_ptr<T> / std::weak_ptr<T> is not a shared owner.
  std::optional<std::string> sharedOwnerReason(const ClassTemplateSpecializationDecl& spec, const std::string& name) {
    const TemplateArgumentList& args = spec.getTemplateArgs();
    if (args.size() == 0 || args[0].getKind() != TemplateArgument::Type)
      return name + " shares ownership (two values may be the same object)";
    QualType t = args[0].getAsType();
    if (t->isArrayType()) return name + " shares ownership of an array (not supported)";
    if (auto w = whyNotValue(t.getUnqualifiedType()))
      return name + " shares ownership (two values may be the same object) of " + typeName(t) +
             ", which is not a value type: " + *w;
    return std::nullopt;
  }

  std::optional<std::string> structuralRecordReason(const CXXRecordDecl& decl) {
    std::string name = recordName(decl);
    const auto* key = decl.getCanonicalDecl();
    if (!inProgress_.insert(key).second) return std::nullopt;  // antagandet
    struct Leave {
      std::set<const CXXRecordDecl*>& s;
      const CXXRecordDecl* k;
      ~Leave() { s.erase(k); }
    } leave{inProgress_, key};
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&decl)) {
      std::string tmpl = withoutTemplateArgs(spec->getSpecializedTemplate()->getQualifiedNameAsString());
      // STN-71: en vy av en temporär array, aldrig en värdetyp (inte heller
      // med `type std::initializer_list` i trust-filen).
      if (tmpl == "std::initializer_list") return name + " is a view of a temporary array";
      // STN-190: std::future<T> from std::async, T a value type or void. It
      // is a value only on its own (a local, a return value, a temporary):
      // inside another type (a container, a field, a capture) or default
      // constructed it may hold no shared state, and get() is then undefined
      // ([futures.unique.future]/3).
      if ((tmpl == "std::future" || tmpl == "std::__basic_future") &&
          decl.getASTContext().getSourceManager().isInSystemHeader(decl.getLocation())) {
        if (inProgress_.size() > 1)
          return name + " inside another type, where it may hold no shared state (STN-190)";
        const TemplateArgumentList& args = spec->getTemplateArgs();
        if (args.size() != 1 || args[0].getKind() != TemplateArgument::Type)
          return name + " is not supported (STN-190)";
        QualType r = args[0].getAsType();
        if (!r->isVoidType())
          if (auto w = whyNotValue(r)) return name + " of " + typeName(r) + ", which is not a value type" + *w;
        if (borrows(r)) return name + " of " + typeName(r) + ", which may borrow (STN-190)";
        assumed_.insert("type std::future");
        return std::nullopt;
      }
      // STN-88: delat ägande. enable_shared_from_this är aldrig en värdetyp.
      // std::shared_ptr<T> och std::weak_ptr<T> är delade ägare (en egen
      // kategori) när T är en värdetyp och inte en array: två vägar kan vara
      // samma objekt, och det når bara läsningar (shallowConst). Utan trust
      // gäller den vanliga regeln nedan.
      if (tmpl == "std::enable_shared_from_this") return name + " shares ownership (two values may be the same object)";
      if (sharedOwnerTemplate(tmpl)) {
        if (auto r = sharedOwnerReason(*spec, name)) return r;
      }
      // STN-4: `type X` gäller bibliotekstyper (i en systemheader), vars
      // fält pork inte ska tolka. En typ i projektet prövas på sina fält som
      // vilken typ som helst: trust-filen kan inte göra ett handtag
      // (`std::vector<int>* p_`) till en värdetyp.
      if (trust_.types.contains(tmpl) && decl.getASTContext().getSourceManager().isInSystemHeader(decl.getLocation())) {
        // STN-177: en ordnad behållare med <=, >=, == eller != som jämförare.
        if (int k = orderingArgument(tmpl); k >= 0 && static_cast<unsigned>(k) < spec->getTemplateArgs().size() &&
                                            spec->getTemplateArgs()[k].getKind() == TemplateArgument::Type)
          if (auto bad = invalidOrdering(spec->getTemplateArgs()[k].getAsType()))
            return name + " orders by " + *bad + ", which is not a strict weak ordering (STN-177, [alg.sorting])";
        // a comparator class that may change the elements it compares.
        if (int k = orderingArgument(tmpl); k >= 0 && static_cast<unsigned>(k) < spec->getTemplateArgs().size() &&
                                            spec->getTemplateArgs()[k].getKind() == TemplateArgument::Type)
          if (const CXXRecordDecl* cmp = spec->getTemplateArgs()[k].getAsType()->getAsCXXRecordDecl();
              cmp != nullptr && !decl.getASTContext().getSourceManager().isInSystemHeader(cmp->getLocation()))
            for (const FunctionDecl* op : comparingFunctions(cmp))
              if (auto bad = writingParameter(*op))
                return name + " orders by '" + cmp->getQualifiedNameAsString() + "::operator()' (" + *bad + ")" +
                       kWritingComparator;
        // ordered by std::less or std::greater (the default), the key
        // class's own operator< or operator> compares.
        if (int k = orderingArgument(tmpl); k >= 0 && static_cast<unsigned>(k) < spec->getTemplateArgs().size() &&
                                            spec->getTemplateArgs()[k].getKind() == TemplateArgument::Type &&
                                            spec->getTemplateArgs()[0].getKind() == TemplateArgument::Type)
          if (const CXXRecordDecl* cmp = spec->getTemplateArgs()[k].getAsType()->getAsCXXRecordDecl(); cmp != nullptr) {
            std::string cn = cmp->getQualifiedNameAsString();
            bool greater = cn == "std::greater" || cn == "std::ranges::greater";
            if (greater || cn == "std::less" || cn == "std::ranges::less")
              for (std::vector<const CXXRecordDecl*> keys = [&] {
                     std::vector<const CXXRecordDecl*> k;
                     orderedClasses(spec->getTemplateArgs()[0].getAsType(), k);
                     return k;
                   }();
                   const CXXRecordDecl* key : keys)
                for (const FunctionDecl* op : userOrdering(key, greater)) {
                  std::string shown = orderingName(*op);
                  if (auto bad = nonStrictBody(op) ? nonStrictBody(op) : nonStrictMember(op))
                    return name + " orders by " + shown + " (" + *bad + "), which is not a strict weak ordering (STN-177, [alg.sorting])";
                  if (auto bad = writingOrdering(*op)) return name + " orders by " + shown + " (" + *bad + ")" + kWritingComparator;
                  assumed_.insert("strict weak order " + shown);
                }
          }
        // a comparator class from the program is assumed to be a
        // strict weak order (the containers are not translated for Silver
        // with one).
        if (int k = orderingArgument(tmpl); k >= 0 && static_cast<unsigned>(k) < spec->getTemplateArgs().size() &&
                                            spec->getTemplateArgs()[k].getKind() == TemplateArgument::Type)
          if (const CXXRecordDecl* cmp = spec->getTemplateArgs()[k].getAsType()->getAsCXXRecordDecl();
              cmp != nullptr && !cmp->isLambda() &&
              !decl.getASTContext().getSourceManager().isInSystemHeader(cmp->getLocation()))
            assumed_.insert("strict weak order '" + cmp->getQualifiedNameAsString() + "::operator()'");
        for (const TemplateArgument& a : spec->getTemplateArgs().asArray())
          if (auto r = templateArgReason(a, name, tmpl)) return r;
        assumed_.insert(typeAssumption(decl, tmpl));
        return std::nullopt;
      }
    } else if (std::string qn = decl.getQualifiedNameAsString();
               trust_.types.contains(qn) && decl.getASTContext().getSourceManager().isInSystemHeader(decl.getLocation())) {
      // STN-4: `type X` för en vanlig klass i en
      // systemheader (std::filesystem::path): hela klassen, inga typargument.
      assumed_.insert("type " + qn);
      return std::nullopt;
    }
    const CXXRecordDecl* rd = decl.getDefinition();
    if (rd == nullptr) return name + " is incomplete";
    if (rd->isLambda()) {
      if (valueClosure(*rd)) return std::nullopt;
      return "lambda closure type";
    }
    if (rd->isUnion()) return name + " is a union";
    if (rd->isPolymorphic()) return name + " is polymorphic";
    // STN-2: icke-virtuella baser som själva är värdetyper (deras fält är en
    // del av objektet). Virtuella baser delar en underobjekt mellan vägar.
    if (rd->getNumVBases() != 0) return name + " has virtual base classes";
    // Samma bas med fält två gånger (D : L, R med L : B och R : B): två
    // B-delobjekt som lånemodellens vägar inte skiljer åt (d.L::v och d.R::v
    // blir båda d.v).
    if (auto twice = repeatedBase(*rd)) return name + " has base " + *twice + " more than once";
    for (const Subobject& o : subobjects(*rd)) {
      if (o.base != nullptr) {
        if (o.base->isVirtual()) return name + " has virtual base classes";
        if (auto w = whyNotValue(o.type())) return "base " + typeName(o.type()) + " of " + name + *w;
        continue;
      }
      std::string field = "field '" + o.field->getNameAsString() + "' of " + name;
      if (o.field->isMutable()) return field + " is mutable";
      // STN-106: ett ägande pekarfält (RAII) är en del av värdet.
      // STN-172: ett observerande `const T*` är ett lån som kan vara null.
      if (o.type()->isPointerType()) {
        if (auto w = whyNotOwningField(*o.field, *rd)) {
          if (owning_.problem(*o.field) == std::nullopt)
            return field + " has type " + typeName(o.type()) + *w;
          if (auto ow = whyNotObservingField(*o.field, *rd))  // as above
            return field + " has type " + typeName(o.type()) +
                   (ow->empty() || ownershipAttempt(*o.field, *rd) ? *w : *ow);
        }
        continue;
      }
      // ett referensfält i ett aggregat är ett lånefält som aldrig är
      // null och aldrig byts (`struct R { const std::string& s; }`), som en
      // pekare som lånemodellen följer (STN-158).
      if (o.type()->isLValueReferenceType()) {
        if (auto w = whyNotReferenceField(o.type(), *rd)) return field + " has type " + typeName(o.type()) + *w;
        continue;
      }
      if (auto w = whyNotFieldType(o.type())) return field + " has type " + typeName(o.type()) + *w;
    }
    // STN-72: egna kopierings-/flyttfunktioner gör inte typen till en
    // icke-värdetyp (fälten är värden, så en kopia kan inte dela minne). De
    // är funktioner som granskas, och varje implicit anrop av dem är ett
    // anrop (STN-23, STN-67).
    return std::nullopt;
  }

  // STN-172: ett observerande pekarfält `const T*`: inte ägande, T en
  // värdetyp eller icke-polymorf objekttyp (som STN-112), inget delete av
  // fältet i klassen, inte i en union, och T når inte klassen (en graf).
  std::optional<std::string> whyNotObservingField(const FieldDecl& f, const CXXRecordDecl& rd) {
    QualType t = f.getType();
    if (t.isVolatileQualified()) return " (volatile)";
    QualType pointee = t->getPointeeType();
    if (pointee.isVolatileQualified()) return "";
    if (pointee->isVoidType() || pointee->isFunctionType() || pointee->isPointerType() || pointee->isArrayType() ||
        pointee->isMemberPointerType())
      return "";
    // Bara egna klasser: en std-typs pekarfält är dess implementation
    // (std::span<const T, N>, __normal_iterator), som STN-4 inte tolkar.
    if (ctx_.getSourceManager().isInSystemHeader(rd.getLocation())) return "";
    if (rd.isUnion()) return " (a pointer field in a union)";
    if (const CXXRecordDecl* prd = pointee->getAsCXXRecordDecl();
        prd != nullptr && prd->hasDefinition() && prd->getDefinition()->isPolymorphic())
      return " (pointer to a polymorphic type)";
    // Grafen före målets typ: en cykel (`A { const B* b; }`, `B { const A* a; }`)
    // skulle annars pröva A och B om varandra utan slut.
    if (graphReaches(pointee, rd))
      return " (" + typeName(pointee.getUnqualifiedType()) + " reaches " + recordName(rd) +
             ": a link in a graph, not a loan, STN-172)";
    // STN-181: `const T*` to a class without a definition in the unit: code
    // here cannot read, call or index through it, only copy, compare and
    // pass it on. A class template specialization may be completed when it
    // is used, so it is judged as before.
    if (opaqueClass(pointee) && pointee.isConstQualified()) {
      if (deletesField(f, rd)) return " (the class deletes it)";
      return std::nullopt;
    }
    if (auto w = whyNotObject(pointee.getUnqualifiedType())) return *w;
    if (deletesField(f, rd)) return " (the class deletes it)";
    return std::nullopt;
  }

  // STN-181: a class (not a template specialization) declared but not
  // defined in the unit.
  static bool opaqueClass(QualType t) {
    const auto* rt = t.getCanonicalType()->getAs<RecordType>();
    if (rt == nullptr) return false;
    const auto* rd = dyn_cast<CXXRecordDecl>(rt->getDecl());
    return rd != nullptr && !isa<ClassTemplateSpecializationDecl>(rd) && !rd->hasDefinition() && !rd->isUnion();
  }

  // Når ett objekt av typen `from` klassen `target` genom fält (också
  // referens- och pekarfält), baser eller typargument, transitivt?
  bool graphReaches(QualType from, const CXXRecordDecl& target) {
    std::set<const Type*> seen;
    return graphReaches(from, target, seen);
  }
  bool graphReaches(QualType from, const CXXRecordDecl& target, std::set<const Type*>& seen) {
    from = from.getNonReferenceType().getCanonicalType().getUnqualifiedType();
    while (from->isPointerType() || from->isArrayType()) {
      from = from->isPointerType() ? from->getPointeeType() : QualType(from->getArrayElementTypeNoTypeQual(), 0);
      from = from.getCanonicalType().getUnqualifiedType();
    }
    const CXXRecordDecl* rd = from->getAsCXXRecordDecl();
    if (rd == nullptr || (rd = rd->getDefinition()) == nullptr) return false;
    if (rd->getCanonicalDecl() == target.getCanonicalDecl()) return true;
    if (!seen.insert(from.getTypePtr()).second) return false;
    for (const CXXBaseSpecifier& b : rd->bases())
      if (graphReaches(b.getType(), target, seen)) return true;
    for (const FieldDecl* fd : rd->fields())
      if (graphReaches(fd->getType(), target, seen)) return true;
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
      for (QualType arg : typeArguments(*spec))
        if (graphReaches(arg, target, seen)) return true;
    return false;
  }

  // a class that deletes its non-const T* field tries to own it.
  static bool ownershipAttempt(const FieldDecl& f, const CXXRecordDecl& rd) {
    return !f.getType()->getPointeeType().isConstQualified() && deletesField(f, rd);
  }

  // Ett delete-uttryck på fältet i någon av klassens medlemsfunktioner.
  static bool deletesField(const FieldDecl& f, const CXXRecordDecl& rd) {
    struct Finder : RecursiveASTVisitor<Finder> {
      const FieldDecl& f;
      bool found = false;
      explicit Finder(const FieldDecl& f) : f(f) {}
      bool VisitCXXDeleteExpr(CXXDeleteExpr* d) {
        if (const auto* m = dyn_cast<MemberExpr>(d->getArgument()->IgnoreParenImpCasts()); m != nullptr && m->getMemberDecl() == &f)
          found = true;
        return true;
      }
    } finder(f);
    for (const CXXMethodDecl* m : rd.methods())
      if (const FunctionDecl* def = m->getDefinition(); def != nullptr && def->getBody() != nullptr)
        finder.TraverseStmt(def->getBody());
    return finder.found;
  }

  // STN-158: ett referensfält godtas i ett rent dataaggregat (inga egna
  // medlemsfunktioner, inga baser) när målet är en värdetyp. Klasser med
  // metoder och referensfält är kontextreferenser (STN-53).
  std::optional<std::string> whyNotReferenceField(QualType t, const CXXRecordDecl& rd) {
    if (!plainAggregate(rd)) return "";
    QualType pointee = t->getPointeeType();
    if (pointee.isVolatileQualified()) return "";
    if (auto w = whyNotValue(pointee.getUnqualifiedType())) return *w;
    return std::nullopt;
  }

  // STN-106: varför fältet inte är ett ägande fält med en värdetyp. Formen
  // förklaras bara för klasser med egen destruktor (ett försök till RAII);
  // annars är skälet bara pekartypen.
  std::optional<std::string> whyNotOwningField(const FieldDecl& f, const CXXRecordDecl& rd) {
    if (auto p = owning_.problem(f)) {
      const CXXDestructorDecl* d = rd.getDestructor();
      if (d != nullptr && d->isUserProvided()) return " (not an owning field, STN-106: " + *p + ")";
      return "";
    }
    QualType pointee = f.getType()->getPointeeType();
    if (auto w = whyNotValue(pointee.getUnqualifiedType())) return " (owns " + typeName(pointee) + *w + ")";
    return std::nullopt;
  }

  OwningFields& owning() { return owning_; }

  // Parametrar: värdetyp, const T& (läsparameter) eller T& (in out) där T är
  // en värdetyp. Aliasing mellan referensparametrar stoppas hos anroparen.
  Reason paramReason(const ParmVarDecl& p) {
    QualType t = p.getType();
    std::string head = "parameter '" + p.getNameAsString() + "' has type " + typeName(t);
    // STN-190: a std::future parameter may hold no shared state (the caller
    // need not be Stone); only a local from std::async is known to.
    if (isFutureType(t.getNonReferenceType()))
      return head + ", which may hold no shared state (STN-190)";
    // a closure that captures by reference, as a parameter (value,
    // const& or forwarding reference): the caller counts the captures as
    // arguments of the call. Inside, the closure can only be called or passed
    // on as such a parameter: it is no value type, so it cannot be kept in a
    // local, a field or a global, or returned.
    if (const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
        rd != nullptr && borrowingClosure(*rd))
      return std::nullopt;
    // STN-51: a port array by value or const&: N port references from the
    // caller. A non-const reference could rebind the caller's elements.
    if (isPortArray(t.getNonReferenceType()) &&
        (!t->isReferenceType() || t.getNonReferenceType().isConstQualified()))
      return std::nullopt;
    // std::span<const T> som värde: en läsvy, som const std::vector<T>& (Span.hpp).
    if (const auto* spec = constSpanSpec(t); spec != nullptr && !t->isReferenceType()) {
      if (auto w = whyNotValue(spanElement(*spec))) return head + *w;
      return std::nullopt;
    }
    // STN-71: std::initializer_list<T> som värde: en läsvy av anroparens
    // temporära array, som lever hela anropet.
    if (auto element = initializerListElement(t); element && !t->isReferenceType()) {
      if (auto w = whyNotListElement(*element)) return head + *w;
      return std::nullopt;
    }
    if (const auto* ref = t->getAs<LValueReferenceType>()) {
      // STN-75: `const T (&a)[N]`, `T (&a)[N]`: en ägd array genom referens.
      if (ref->getPointeeType()->isConstantArrayType()) {
        if (auto w = whyNotOwnedArray(ref->getPointeeType())) return head + *w;
        return std::nullopt;
      }
      if (auto w = whyNotObject(ref->getPointeeType())) return head + *w;
      return std::nullopt;
    }
    // STN-72: T&& i flyttkonstruktorn och flyttilldelningen av T själv, som
    // en T& (anroparen har gett upp värdet: std::move(x), STN-57, eller en
    // temporär).
    if (isMoveSource(p)) {
      if (auto w = whyNotValue(t.getNonReferenceType())) return head + *w;
      return std::nullopt;
    }
    // STN-112: en observerande pekare till en värde- eller (icke-polymorf)
    // objekttyp; lånen och null följer lånemodellen.
    // a pointer to a polymorphic type is a reference that may be null;
    // arithmetic and indexing stay rejected for every pointer (STN-39), so a
    // Base* cannot step into an array of Derived ([expr.add]/6).
    if (t->isPointerType()) {
      QualType pointee = t->getPointeeType();
      if (isLoanValue(t)) return std::nullopt;
      if (pointee->isVoidType() || pointee->isFunctionType()) return head;
      if (auto w = whyNotObject(pointee)) return head + *w;
      return head;
    }
    // a std iterator by value (`template <class It> void
    // my_sort(It first, It last)`): a position in the caller's object, as a
    // local iterator. Iterator parameters of one type point into one object;
    // the loan model has the callers show it.
    if (stdIteratorType(t) && isLoanValue(t)) return std::nullopt;
    if (auto w = whyNotValue(t)) return head + *w;
    return std::nullopt;
  }

  // a std iterator class (it has iterator_category), not a view.
  static bool stdIteratorType(QualType t) {
    const CXXRecordDecl* rd = t.getCanonicalType()->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition() || !isGslPointerRecord(*rd)) return false;
    if (!rd->getASTContext().getSourceManager().isInSystemHeader(rd->getLocation())) return false;
    std::string n = rd->getQualifiedNameAsString();
    if (!n.starts_with("std::") && !n.starts_with("__gnu_cxx::")) return false;
    return !rd->lookup(&rd->getASTContext().Idents.get("iterator_category")).empty();
  }

  // std::locale::facet or a facet of the library's (std::numpunct<char>):
  // its state is private to the library's locale code.
  static bool localeFacet(const CXXRecordDecl& rd) {
    if (!rd.getASTContext().getSourceManager().isInSystemHeader(rd.getLocation())) return false;
    if (rd.getQualifiedNameAsString() == "std::locale::facet") return true;
    const CXXRecordDecl* def = rd.getDefinition();
    if (def == nullptr) return false;
    return !def->forallBases([](const CXXRecordDecl* b) {
      return b->getQualifiedNameAsString() != "std::locale::facet";
    });
  }

  // Parametern T&& i T(T&&) eller T::operator=(T&&).
  static bool isMoveSource(const ParmVarDecl& p) {
    if (!p.getType()->isRValueReferenceType()) return false;
    const auto* md = dyn_cast_or_null<CXXMethodDecl>(p.getDeclContext());
    if (md == nullptr) return false;
    const auto* ctor = dyn_cast<CXXConstructorDecl>(md);
    return (ctor != nullptr && ctor->isMoveConstructor()) || md->isMoveAssignmentOperator();
  }


  // Medlemsfunktioner: `this` är en const T& (const-metod) eller T& (övriga).
  Reason methodReason(const CXXMethodDecl& md) {
    if (md.isStatic()) return std::nullopt;  // ingen this: som en fri funktion
    if (md.isExplicitObjectMemberFunction()) return "explicit object member function (not supported yet)";
    if (md.isVolatile()) return "volatile member function";
    if (auto r = objectReason(*md.getParent()))
      return "member of non-object type " + recordName(*md.getParent()) + " (" + *r + ")";
    return std::nullopt;
  }

 private:
  std::optional<std::string> templateArgReason(const TemplateArgument& a, const std::string& owner,
                                              const std::string& tmpl = "") {
    if (a.getKind() == TemplateArgument::Pack) {
      for (const TemplateArgument& p : a.pack_elements())
        if (auto r = templateArgReason(p, owner, tmpl)) return r;
      return std::nullopt;
    }
    if (a.getKind() != TemplateArgument::Type) return std::nullopt;  // heltal o.d.
    // a closure type, even a value one, is no argument of a std class
    // template: std code may call it (a comparator, a hash) where no lambda
    // body is checked (`std::set<int, decltype(cmp)>` default-constructs one).
    if (const CXXRecordDecl* rd = a.getAsType()->getAsCXXRecordDecl(); rd != nullptr && rd->isLambda())
      return "template argument " + typeName(a.getAsType()) + " of " + owner + " is a lambda closure type";
    // [unique.ptr.runtime]: std::unique_ptr<T[]> owns an array of T on the
    // heap, made by new T[n] or make_unique<T[]>(n); its deleter is
    // default_delete<T[]>. The array is T's: a value type when T is one.
    if ((tmpl == "std::unique_ptr" || tmpl == "std::default_delete") && a.getAsType()->isIncompleteArrayType()) {
      QualType element = a.getAsType()->getAsArrayTypeUnsafe()->getElementType();
      if (auto w = whyNotValue(element))
        return "template argument " + typeName(a.getAsType()) + " of " + owner + " is not a value type" + *w;
      return std::nullopt;
    }
    // std::unique_ptr<B> for a polymorphic base B with a virtual
    // destructor. Destroying it runs the destructor of whatever class D the
    // pointer owns: "dispatch B::~B".
    if ((tmpl == "std::unique_ptr" || tmpl == "std::default_delete") && polymorphicBase(a.getAsType())) {
      const CXXRecordDecl* rd = a.getAsType()->getAsCXXRecordDecl()->getDefinition();
      assumed_.insert("dispatch " + rd->getDestructor()->getQualifiedNameAsString());
      return std::nullopt;
    }
    // STN-160: en observerande pekare (lånevärde, STN-39/112) som element i
    // en betrodd std-mall (`std::vector<const Pass*>`): lånen och null följer
    // lånemodellen, som för en behållare av vyer (STN-93).
    if (observingPointer(a.getAsType())) return std::nullopt;
    // STN-4: `void` (också const void) lagrar inget: `std::expected<void, E>`
    // håller bara E, `std::less<>` ingenting. `void*` är en pekare och prövas
    // som en sådan.
    if (a.getAsType()->isVoidType()) return std::nullopt;
    if (auto w = whyNotValue(a.getAsType()))
      return "template argument " + typeName(a.getAsType()) + " of " + owner +
             " is not a value type" + *w;
    return std::nullopt;
  }

  static std::optional<std::string> userProvidedSpecialMember(const CXXRecordDecl& rd) {
    for (const CXXConstructorDecl* c : rd.ctors()) {
      if (c->isCopyConstructor() && c->isUserProvided()) return "copy constructor";
      if (c->isMoveConstructor() && c->isUserProvided()) return "move constructor";
    }
    for (const CXXMethodDecl* m : rd.methods()) {
      if (m->isCopyAssignmentOperator() && m->isUserProvided()) return "copy assignment operator";
      if (m->isMoveAssignmentOperator() && m->isUserProvided()) return "move assignment operator";
    }
    return std::nullopt;  // en egen destruktor är tillåten (STN-68)
  }

 public:
  const ASTContext& context() const { return ctx_; }

 private:
  const ASTContext& ctx_;
  PrintingPolicy policy_;
  const TrustList& trust_;
  std::set<std::string>& assumed_;
  const LoanSummaries* summaries_;
  std::set<const CXXRecordDecl*> inProgress_;  // recordReason på väg ner (STN-63)
  std::set<const CXXRecordDecl*> objectInProgress_;  // objectReason on the way down
  OwningFields owning_;                         // STN-106
};

// ---------------------------------------------------------------------------
// Vägar (variabel/fält) för aliasing-kontroll
// ---------------------------------------------------------------------------

// a, a.b.c, this->x (eller bara x i en metod), *this. Två vägar överlappar
// om de har samma rot och den ena är ett prefix av den andra.
//
// En lokal referens bunden till en väg löses upp till den vägen. En referens
// bunden till ett element (`Vec2& p = t.players[i]`) blir en *öppen* väg till
// behållaren (`t.players`): någon okänd del av den. Fältåtkomst på en öppen
// väg förfinar den inte. Vägarna används för G4 (vad som skrivs, `written_`),
// std::move (STN-57) och dolda referenser (hiddenAlias); lån och alias mellan
// argument avgör lånemodellen (LoanCheck).
struct Path {
  const Decl* root = nullptr;  // nullptr = this
  std::vector<const FieldDecl*> fields;
  std::string text;            // som i källan: "b.pos", "p"
  bool open = false;

  bool overlaps(const Path& o) const {
    if (root != o.root) return false;
    for (std::size_t i = 0; i < std::min(fields.size(), o.fields.size()); ++i)
      if (fields[i] != o.fields[i]) return false;
    return true;
  }
};

// STN-73: en icke-const metod i C som returnerar C& (operator=, +=). I
// Stone får den bara returnera *this, så anroparen vet att resultatet är
// objektet. Inte för betrodd kod och std, vars kropp inte granskas här.
bool returnsThis(const FunctionDecl& fd) {
  const auto* md = dyn_cast<CXXMethodDecl>(&fd);
  if (md == nullptr || !md->isInstance() || md->isConst() || isa<CXXConstructorDecl>(md)) return false;
  const auto* ref = md->getReturnType()->getAs<LValueReferenceType>();
  if (ref == nullptr || ref->getPointeeType().isConstQualified() || ref->getPointeeType().isVolatileQualified())
    return false;
  const ASTContext& ctx = md->getASTContext();
  return ctx.hasSameType(ref->getPointeeType().getCanonicalType(),
                         ctx.getCanonicalTagType(md->getParent()));
}

// STN-76: en icke-const metod som returnerar T& (T inte klassen själv,
// int& operator[]). Den får bara returnera en väg in i *this.
bool returnsMemberRef(const FunctionDecl& fd) {
  const auto* md = dyn_cast<CXXMethodDecl>(&fd);
  if (md == nullptr || !md->isInstance() || md->isConst() || isa<CXXConstructorDecl>(md) || returnsThis(fd))
    return false;
  if (md->getRefQualifier() == RQ_RValue) return false;
  const auto* ref = md->getReturnType()->getAs<LValueReferenceType>();
  return ref != nullptr && !ref->getPointeeType().isConstQualified() && !ref->getPointeeType().isVolatileQualified();
}

bool returnsMemberRefChecked(const FunctionDecl& fd) {
  return returnsMemberRef(fd) && !fd.getASTContext().getSourceManager().isInSystemHeader(fd.getLocation()) &&
         !hasAnnotation(fd, "pork::trusted");
}

// STN-10: en egen const-metod som returnerar const T& och inte har några
// referensparametrar: resultatet kan bara peka in i *this.
bool returnsConstRefIntoThis(const FunctionDecl& fd) {
  const auto* md = dyn_cast<CXXMethodDecl>(&fd);
  if (md == nullptr || !md->isInstance() || !md->isConst()) return false;
  const auto* ref = md->getReturnType()->getAs<LValueReferenceType>();
  if (ref == nullptr || !ref->getPointeeType().isConstQualified()) return false;
  for (const ParmVarDecl* p : md->parameters())
    if (p->getType()->isReferenceType() || p->getType()->isPointerType()) return false;
  return !fd.getASTContext().getSourceManager().isInSystemHeader(fd.getLocation()) &&
         !hasAnnotation(fd, "pork::trusted");
}

bool returnsThisChecked(const FunctionDecl& fd) {
  return returnsThis(fd) && !fd.getASTContext().getSourceManager().isInSystemHeader(fd.getLocation()) &&
         !hasAnnotation(fd, "pork::trusted");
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

// STN-191: appended to the reason when a pointer into an array is rejected.
constexpr const char* kArrayFormsHint =
    " (into an array, Stone permits *(a + k) with a constant k < N, one range of the array given to a std "
    "function, and for (T* p = a; p != a + N; ++p) reading through p; of c.data() on a vector, string or span "
    "only the range [c.data(), c.data() + c.size()) and that loop: STN-191)";

// ---------------------------------------------------------------------------
// Satser och uttryck
// ---------------------------------------------------------------------------

class Checker {
 public:
  Checker(TypeRules& types, std::map<std::string, Callee>& callees)
      : types_(types), callees_(callees) {}

  // --reasons-out: statements and steps after the first obstacle are checked
  // too, and their reasons go to `out`. The first reason is still the one
  // returned, so the verdict does not change.
  void collectAll(std::vector<std::string>* out) { collect_ = out; }

  // Skalärer i `fd` som får deklareras utan initierare: clangs analys av
  // oinitierade värden har körts, och `maybe` är de som kan läsas otilldelade.
  void allowUnassigned(const FunctionDecl& fd, std::set<const VarDecl*> maybe,
                       std::set<const UnaryOperator*> early) {
    analysed_ = &fd;
    maybeUnassigned_ = std::move(maybe);
    addressBeforeAssigned_ = std::move(early);
  }
  // Funktionen returnerar `const T&` (se checkFunction och refReturnSource).
  void allowRefReturn() { refReturn_ = true; }
  // Funktionen returnerar `const T*` (se checkFunction och pointerReturnSource).
  void allowPointerReturn() { pointerReturn_ = true; }
  // STN-170: en egen inserterare returnerar sin ström (`return out << x;`).
  void allowStreamReturn(const ParmVarDecl* stream) { streamReturn_ = stream; }
  void allowThisReturn() { thisReturn_ = true; }
  void allowMemberRef() { memberRef_ = true; }
  // STN-187: the one declaration in main that copies the command line.
  void allowArgvCopy(const VarDecl* v) { argvCopy_ = v; }
  // STN-191: the decays and steps of positions in an owned array that stay
  // inside it (ArrayPositions.hpp).
  void allowArrayPositions(ArrayPositions p) { positions_ = std::move(p); }
  // `++p` on a local pointer that starts in an array: the reason names STN-191.
  bool localPointerFromArray(const Expr* e) const {
    const VarDecl* v = array_positions::localRef(e);
    return v != nullptr && v->getInit() != nullptr && array_positions::intoArray(v->getInit(), types_.context());
  }
  // STN-188: locals that compositionRoots has judged as composition roots.
  // STN-188: the name of a composition root (as the object of a call, or an
  // argument); its class was judged by compositionRoots.
  bool rootName(const Expr* e) const {
    const auto* d = dyn_cast<DeclRefExpr>(e->IgnoreParens());
    return d != nullptr && roots_.contains(dyn_cast<VarDecl>(d->getDecl()));
  }
  void allowRoots(std::set<const VarDecl*> roots) {
    roots_ = std::move(roots);
    for (const VarDecl* v : roots_) {
      const Expr* init = v->getInit();
      // a temporary among the arguments (a value parameter) wraps the
      // construction in its cleanups; the wrapper is the root's too.
      rootConstructs_.insert(init);
      if (const auto* w = dyn_cast<ExprWithCleanups>(init)) init = w->getSubExpr();
      rootConstructs_.insert(init->IgnoreImplicit());
    }
  }
  // STN-173: en medlem i en vytyp U (`view U S`) med samma namn och
  // form som en i S: U:s eget pekarfält får indexeras och flyttas.
  void allowViewField(const CXXMethodDecl& m, const ViewInfo& v) {
    viewRecord_ = m.getParent();
    viewMethod_ = &m;
    viewInfo_ = v;
    viewLabel_ = v.label;
  }

  // `data_` eller `this->data_`: ett pekarfält i vytypen, läst ur *this.
  bool ownViewField(const Expr* e) const {
    if (viewRecord_ == nullptr) return false;
    const auto* m = dyn_cast<MemberExpr>(e->IgnoreParenImpCasts());
    if (m == nullptr || !isa<CXXThisExpr>(m->getBase()->IgnoreParenImpCasts())) return false;
    const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
    return f != nullptr && f->getParent()->getCanonicalDecl() == viewRecord_->getCanonicalDecl() &&
           f->getType()->isPointerType();
  }

  // STN-173: bara S:s egna uttryck på vyns pekarfält, med S:s
  // parameter oförändrad (viewMemberProblem): `data_[i]` i operator[](i),
  // `data_[0]` i front(), `data_[size_ - 1]` i back(), `data_ += n` i
  // remove_prefix(n). Då är antagandet `view U S` exakt S:s förvillkor.
  bool viewFieldStep(const Expr* pointer, const Expr* offset, bool compound = false) {
    if (!ownViewField(pointer) || !offset->getType()->isIntegerType() || viewMethod_ == nullptr) return false;
    const CXXMethodDecl& m = *viewMethod_;
    std::string name = m.isOverloadedOperator() ? (m.getOverloadedOperator() == OO_Subscript ? "[]" : "")
                                                : m.getNameAsString();
    const Expr* o = offset->IgnoreParenImpCasts();
    auto literal = [&](const Expr* e, unsigned k) {
      const auto* l = dyn_cast<IntegerLiteral>(e->IgnoreParenImpCasts());
      return l != nullptr && l->getValue() == k;
    };
    bool ok = false;
    if (compound) {
      ok = name == "remove_prefix" && view_detail::paramRef(o) == m.getParamDecl(0);
    } else if (name == "[]") {
      ok = view_detail::paramRef(o) == m.getParamDecl(0);
    } else if (name == "front") {
      ok = literal(o, 0);
    } else if (name == "back") {
      const auto* b = dyn_cast<BinaryOperator>(o);
      ok = b != nullptr && b->getOpcode() == BO_Sub && view_detail::ownField(b->getLHS(), viewInfo_) == viewInfo_.size &&
           literal(b->getRHS(), 1);
    }
    if (!ok) return false;
    types_.assume(viewLabel_);
    return true;
  }

  // Levande variabler efter varje uttryck i funktionens CFG (STN-57, std::move).
  // Undantaget (STN-17): `&x` till en lokal pekare och `[&x]` i en lambda som
  // initierar x (localInitialization har följt dem).
  void allowAliasInit(const std::set<const UnaryOperator*>& addresses,
                      std::set<std::pair<const LambdaExpr*, const VarDecl*>> captures) {
    for (const UnaryOperator* u : addresses) addressBeforeAssigned_.erase(u);
    aliasCaptures_ = std::move(captures);
  }
  void allowOutInit(std::set<const VarDecl*> structs, std::set<const Expr*> outArgs,
                    std::map<const VarDecl*, std::string> why) {
    outInitStructs_ = std::move(structs);
    outArgs_ = std::move(outArgs);
    outInitWhy_ = std::move(why);
  }

  // "local variable 'a' is not initialized", med var analysen såg en läsning.
  std::string notInitialized(const VarDecl& vd) const {
    std::string out = "local variable '" + localName(vd) + "' is not initialized";
    if (auto it = outInitWhy_.find(&vd); it != outInitWhy_.end()) out += ": the function " + it->second;
    return out;
  }

  void setLiveness(const FunctionDecl& fd, std::map<const Stmt*, std::set<const VarDecl*>> live) {
    liveAfter_ = std::move(live);
    moveFunction_ = &fd;
  }

  Checker(TypeRules& types, std::map<std::string, Callee>& callees, std::set<const VarDecl*>& written)
      : types_(types), callees_(callees), written_(written) {}

  // Funktionskroppen: inledande PORK_PRE/PORK_POST är rena villkor, sedan
  // vanliga satser. `fd` = funktionen (nullptr för en lambdakropp: där finns
  // inga kontrakt).
  // STN-66: initieringslistan i en konstruktor, före kroppen. Objektet är inte
  // färdigt, så ingen initierare får använda *this; när kroppen börjar ska
  // alla fält vara initierade.
  Reason ctorInits(const CXXConstructorDecl& ctor) {
    const CXXRecordDecl& rd = *ctor.getParent();
    std::set<const FieldDecl*> done;
    std::set<const Type*> bases;
    for (const CXXCtorInitializer* init : ctor.inits()) {
      const Expr* e = init->getInit();
      if (init->isBaseInitializer() && isa<InitListExpr>(e->IgnoreImplicit())) {
        // Aggregatbas: `Coordinates{a, b}` (STN-2), granskas som en egen initiering.
        if (usesThis(e)) return "initializer of base " + types_.typeName(QualType(init->getBaseClass(), 0)) +
                                " uses *this";
        if (auto r = effectAllowed(e)) return r;
        bases.insert(init->getBaseClass()->getCanonicalTypeUnqualified().getTypePtr());
        continue;
      }
      if (init->isBaseInitializer() || init->isDelegatingInitializer()) {
        const auto* ce = dyn_cast<CXXConstructExpr>(e->IgnoreImplicit());
        if (ce == nullptr) return std::string("unsupported base initializer");
        if (init->isBaseInitializer()) {
          // En trivial standardkonstruktor lämnar basens fält oinitierade
          // (som ett fält, STN-66); en tom bas har inget att initiera.
          if (isUninitializedConstruct(ce) && hasFields(QualType(init->getBaseClass(), 0)))
            return "base " + types_.typeName(QualType(init->getBaseClass(), 0)) + " of " + recordName(rd) +
                   " is not initialized by the constructor";
          bases.insert(init->getBaseClass()->getCanonicalTypeUnqualified().getTypePtr());
        }
        if (usesThis(ce))  // LocalCheck 7: en delegerande initierare har ingen bas
          return init->isDelegatingInitializer()
                     ? std::string("delegating initializer uses *this")
                     : "initializer of base " + types_.typeName(QualType(init->getBaseClass(), 0)) + " uses *this";
        if (auto r = constructorCall(*ce)) return r;
        if (init->isDelegatingInitializer()) return std::nullopt;  // målet initierar alla fält
        continue;
      }
      const FieldDecl* f = init->getMember();
      if (f == nullptr || init->isIndirectMemberInitializer())
        return std::string("member initializer of an anonymous struct or union");
      std::string name = "'" + f->getNameAsString() + "'";
      // En standardinitierare som konstruktorn använder granskas här, i
      // konstruktorns sammanhang, inte som CXXDefaultInitExpr i expr().
      if (const auto* d = dyn_cast<CXXDefaultInitExpr>(e)) e = d->getExpr();
      if (usesThisExceptInitialized(e, rd, done)) return "initializer of " + name + " uses *this";
      if (f->getType()->isReferenceType()) {
        const auto* ref = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
        const auto* p = ref == nullptr ? nullptr : dyn_cast<ParmVarDecl>(ref->getDecl());
        if (p == nullptr || !p->getType()->isReferenceType())
          return "reference field " + name + " must be bound to a reference parameter";
        markRead(e);
      } else if (types_.isOwnedArray(f->getType())) {
        if (auto r = arrayElements(e)) return r;
      } else if (staticStringInit(e, f->getType())) {
      } else if (types_.isPortArray(f->getType())) {
        // STN-51: a port array, like a port reference, is set only from a
        // parameter of the same type: a copy of the caller's references.
        const Expr* src = e;
        if (const auto* ce = dyn_cast<CXXConstructExpr>(src->IgnoreParenImpCasts());
            ce != nullptr && ce->getNumArgs() == 1 && ce->getConstructor()->isCopyOrMoveConstructor())
          src = ce->getArg(0);
        const auto* ref = dyn_cast<DeclRefExpr>(src->IgnoreParenImpCasts());
        const auto* p = ref == nullptr ? nullptr : dyn_cast<ParmVarDecl>(ref->getDecl());
        if (p == nullptr || !types_.isPortArray(p->getType().getNonReferenceType()))
          return "port array " + name + " must be copied from a parameter of its type";
      } else if (auto r = effectAllowed(e)) {  // en egen initiering, som `T x = f(y);`
        return r;
      }
      done.insert(f);
    }
    // STN-183: arrays of scalars that the start of the body fills.
    std::set<const FieldDecl*> filled = bodyFills(ctor);
    // En bas utan initierare (trivial standardkonstruktor) lämnar sina fält
    // oinitierade, som ett fält utan initierare.
    for (const Subobject& o : subobjects(rd)) {
      if (o.field != nullptr && !done.contains(o.field) && !filled.contains(o.field))
        return "field '" + o.field->getNameAsString() + "' of " + recordName(rd) + " is not initialized by the constructor";
      if (o.base != nullptr && !bases.contains(o.type()->getCanonicalTypeUnqualified().getTypePtr()) &&
          hasFields(o.type()))
        return "base " + types_.typeName(o.type()) + " of " + recordName(rd) + " is not initialized by the constructor";
    }
    return std::nullopt;
  }

  // STN-183: the fields of the constructor's class that are arrays of
  // scalars without an initializer and that the start of the body fills
  // before anything uses *this: statements without `this` and without jumps,
  // then for each such array `a[0] = e; ... a[k-1] = e;` with constant
  // indices in order and `for (int i = k; i < N; ++i) a[i] = e;` up to its
  // size, where no e uses *this. A use of *this (a read, a call, `this` as an
  // argument) or anything else ends the start.
  std::set<const FieldDecl*> bodyFills(const CXXConstructorDecl& ctor) const {
    std::set<const FieldDecl*> out;
    const auto* body = dyn_cast_or_null<CompoundStmt>(ctor.getBody());
    if (body == nullptr) return out;
    ASTContext& ctx = ctor.getASTContext();
    const CXXRecordDecl* rd = ctor.getParent();
    std::function<bool(const Stmt*)> usesThis = [&](const Stmt* x) {
      if (x == nullptr) return false;
      if (isa<CXXThisExpr>(x)) return true;
      return std::ranges::any_of(x->children(), [&](const Stmt* k) { return usesThis(k); });
    };
    std::function<bool(const Stmt*)> jumps = [&](const Stmt* x) {
      if (x == nullptr || isa<LambdaExpr>(x)) return false;
      if (isa<BreakStmt, ContinueStmt, ReturnStmt, GotoStmt, IndirectGotoStmt, CXXThrowExpr, CoreturnStmt>(x)) return true;
      return std::ranges::any_of(x->children(), [&](const Stmt* k) { return jumps(k); });
    };
    // `this->a[idx]` for an array field a of scalars without an initializer.
    auto element = [&](const Expr* l, const Expr*& idx) -> const FieldDecl* {
      const auto* as = dyn_cast<ArraySubscriptExpr>(l->IgnoreParens());
      if (as == nullptr) return nullptr;
      const auto* me = dyn_cast<MemberExpr>(as->getBase()->IgnoreParenImpCasts());
      const auto* f = me != nullptr ? dyn_cast<FieldDecl>(me->getMemberDecl()) : nullptr;
      if (f == nullptr || f->getParent() != rd || f->hasInClassInitializer() ||
          !isa<CXXThisExpr>(me->getBase()->IgnoreParenImpCasts()))
        return nullptr;
      const auto* at = ctx.getAsConstantArrayType(f->getType());
      if (at == nullptr || !at->getElementType()->isScalarType()) return nullptr;
      idx = as->getIdx()->IgnoreParenImpCasts();
      return f;
    };
    auto size = [&](const FieldDecl* f) {
      return static_cast<int64_t>(ctx.getAsConstantArrayType(f->getType())->getSize().getZExtValue());
    };
    // `a[idx] = e` with e not using *this.
    auto assignment = [&](const Stmt* st, const Expr*& idx) -> const FieldDecl* {
      const auto* e = dyn_cast_or_null<Expr>(st);
      const auto* bo = e != nullptr ? dyn_cast<BinaryOperator>(e->IgnoreParens()) : nullptr;
      if (bo == nullptr || bo->getOpcode() != BO_Assign || usesThis(bo->getRHS())) return nullptr;
      return element(bo->getLHS(), idx);
    };
    std::map<const FieldDecl*, int64_t> next;  // the next element to fill
    bool fillsStarted = false;
    for (const Stmt* st : body->body()) {
      const Expr* idx = nullptr;
      if (const FieldDecl* f = assignment(st, idx)) {
        std::optional<llvm::APSInt> c = idx->getIntegerConstantExpr(ctx);
        if (!c || c->getExtValue() != next[f]) break;
        ++next[f];
        fillsStarted = true;
        continue;
      }
      if (const auto* fs = dyn_cast<ForStmt>(st)) {
        // for (int i = c0; i < c1; ++i) a[i] = e;
        const auto* ds = dyn_cast_or_null<DeclStmt>(fs->getInit());
        const auto* i = ds != nullptr && ds->isSingleDecl() ? dyn_cast<VarDecl>(ds->getSingleDecl()) : nullptr;
        const auto* cond =
            dyn_cast_or_null<BinaryOperator>(fs->getCond() != nullptr ? fs->getCond()->IgnoreParenImpCasts() : nullptr);
        const auto* inc = dyn_cast_or_null<UnaryOperator>(fs->getInc() != nullptr ? fs->getInc()->IgnoreParens() : nullptr);
        const Stmt* one = fs->getBody();
        if (const auto* cs = dyn_cast_or_null<CompoundStmt>(one)) one = cs->size() == 1 ? cs->body_front() : nullptr;
        const Expr* at = nullptr;
        const FieldDecl* f = one != nullptr ? assignment(one, at) : nullptr;
        const auto* atVar = at != nullptr ? dyn_cast<DeclRefExpr>(at) : nullptr;
        if (i == nullptr || !i->getType()->isIntegerType() || i->getInit() == nullptr || cond == nullptr ||
            (cond->getOpcode() != BO_LT && cond->getOpcode() != BO_LE) || inc == nullptr || !inc->isIncrementOp() ||
            f == nullptr || atVar == nullptr || atVar->getDecl() != i || fs->getConditionVariable() != nullptr)
          break;
        const auto* lhs = dyn_cast<DeclRefExpr>(cond->getLHS()->IgnoreParenImpCasts());
        const auto* incVar = dyn_cast<DeclRefExpr>(inc->getSubExpr()->IgnoreParens());
        std::optional<llvm::APSInt> c0 = i->getInit()->getIntegerConstantExpr(ctx);
        std::optional<llvm::APSInt> c1 = cond->getRHS()->getIntegerConstantExpr(ctx);
        if (lhs == nullptr || lhs->getDecl() != i || incVar == nullptr || incVar->getDecl() != i || !c0 || !c1 ||
            usesThis(cond) || jumps(fs->getBody()))
          break;
        // i is only read in the body: no write to it besides the increment.
        bool written = false;
        std::function<void(const Stmt*)> w = [&](const Stmt* x) {
          if (x == nullptr) return;
          if (const auto* u = dyn_cast<UnaryOperator>(x); u != nullptr && (u->isIncrementDecrementOp() || u->getOpcode() == UO_AddrOf))
            if (const auto* d = dyn_cast<DeclRefExpr>(u->getSubExpr()->IgnoreParens()); d != nullptr && d->getDecl() == i)
              written = true;
          if (const auto* b = dyn_cast<BinaryOperator>(x); b != nullptr && b->isAssignmentOp())
            if (const auto* d = dyn_cast<DeclRefExpr>(b->getLHS()->IgnoreParens()); d != nullptr && d->getDecl() == i)
              written = true;
          for (const Stmt* k : x->children()) w(k);
        };
        w(fs->getBody());
        int64_t lo = c0->getExtValue(), end = c1->getExtValue() + (cond->getOpcode() == BO_LE ? 1 : 0);
        if (written || lo != next[f] || end != size(f) || lo >= end) break;
        next[f] = end;
        fillsStarted = true;
        continue;
      }
      // Before the fills: a statement that neither uses *this nor jumps.
      if (fillsStarted || usesThis(st) || jumps(st)) break;
    }
    for (const auto& [f, n] : next)
      if (n == size(f)) out.insert(f);
    return out;
  }

  Reason body(const Stmt* s, const FunctionDecl* fd = nullptr) {
    if (isa_and_nonnull<CXXTryStmt>(s)) return std::string("a function-try-block (STN-175: only a try block in the body)");
    const auto* cs = dyn_cast_or_null<CompoundStmt>(s);
    if (cs == nullptr) return stmt(s);
    auto it = cs->body_begin();
    for (; it != cs->body_end(); ++it) {
      if (const Expr* cond = preCondition(*it)) {
        if (fd == nullptr) return std::string("PORK_PRE in a lambda");
        if (auto r = expr(cond)) return r;
      } else if (auto a = fd == nullptr ? std::nullopt
                                        : assertMacro(*it, types_.context().getSourceManager(),
                                                      types_.context().getLangOpts())) {
        pureCondition_ = true;  // STN-20: ingen sidoeffekt i villkoret
        Reason r = expr(a->condition);  // förvillkor (se CTranslate)
        pureCondition_ = false;
        if (r) return r;
      } else if (fd != nullptr && disabledAssert(*it, types_.context().getSourceManager(),
                                                 types_.context().getLangOpts())) {
        // assert med NDEBUG: samma plats i inledningen, inget att granska.
      } else if (const LambdaExpr* post = postCondition(*it)) {
        if (fd == nullptr) return std::string("PORK_POST in a lambda");
        if (auto r = postReason(*fd, *post)) return r;
      } else if (const Expr* value = unchangedValue(*it)) {
        // SLV-49: ett heltal, bool eller enum, ett rent uttryck över
        // parametrarna och *this (inga lokala finns ännu: inledningen).
        if (fd == nullptr) return std::string("PORK_UNCHANGED in a lambda");
        if (isa<CXXConstructorDecl>(fd) || isa<CXXDestructorDecl>(fd))
          return std::string("PORK_UNCHANGED in a constructor or destructor");
        if (!value->getType()->isIntegralOrEnumerationType())
          return std::string("PORK_UNCHANGED needs an integer, bool or enum value");
        markRead(value);  // STN-144: som PORK_OLD
        if (auto r = expr(value)) return r;
      } else if (flowRequirement(*it) != nullptr) {
        // BRZ-1: platserna granskas mot flödet (FlowBuild), inget körs.
        if (fd == nullptr) return std::string("PORK_DEPENDS in a lambda");
      } else {
        break;
      }
    }
    Reason first;
    for (; it != cs->body_end(); ++it)
      if (note(first, stmt(*it))) return first;
    return first;
  }

  Reason stmt(const Stmt* s) { return stmtImpl(withoutHints(s)); }

  // The first reason is kept and returned; with collect_ the later ones are
  // recorded and the caller goes on. True: stop here (no collection).
  bool note(Reason& first, Reason r) {
    if (!r) return false;
    if (!first) {
      first = std::move(r);
      return collect_ == nullptr;
    }
    collect_->push_back(*r);
    return false;
  }

 private:
  Reason stmtImpl(const Stmt* s) {
    if (s == nullptr) return std::nullopt;

    // assert(c): bara villkoret är koden (se Assert.hpp), och det är rent.
    if (auto a = assertMacro(s, types_.context().getSourceManager(), types_.context().getLangOpts())) {
      pureCondition_ = true;  // STN-20: ingen sidoeffekt i villkoret (NDEBUG tar bort det)
      Reason r = expr(a->condition);
      pureCondition_ = false;
      return r;
    }

    if (const auto* e = dyn_cast<Expr>(s)) {
      const Expr* inner = e;
      if (const auto* fe = dyn_cast<FullExpr>(inner)) inner = fe->getSubExpr();
      if (const auto* te = dyn_cast<CXXThrowExpr>(inner->IgnoreParens())) return throwStmt(*te);
      return exprStmt(e);
    }

    if (const auto* cs = dyn_cast<CompoundStmt>(s)) {
      Reason first;
      for (const Stmt* child : cs->body())
        if (note(first, stmt(child))) return first;
      return first;
    }
    if (isa<NullStmt, BreakStmt, ContinueStmt>(s)) return std::nullopt;
    if (const auto* rs = dyn_cast<ReturnStmt>(s)) {
      if (thisReturn_) {  // STN-73
        const auto* u = rs->getRetValue() ? dyn_cast<UnaryOperator>(stripNoOp(rs->getRetValue())) : nullptr;
        if (u == nullptr || u->getOpcode() != UO_Deref || !isa<CXXThisExpr>(stripNoOp(u->getSubExpr())))
          return std::string("a method returning its own class by reference may only return *this");
        return std::nullopt;
      }
      if (memberRef_) {  // STN-76
        if (auto r = memberRefSource(rs->getRetValue())) return r;
        return effectAllowedInBranches(rs->getRetValue());
      }
      if (pointerReturn_) return pointerReturnSource(rs->getRetValue());
      if (streamReturn_) return streamReturnSource(rs->getRetValue());
      if (refReturn_) {
        if (auto r = refReturnSource(rs->getRetValue())) return r;
        markRead(rs->getRetValue());  // const T& till behållaren: en const-läsning
        return expr(rs->getRetValue());
      }
      return effectAllowed(rs->getRetValue());
    }
    if (const auto* ds = dyn_cast<DeclStmt>(s)) return declStmt(ds);
    // I källordning: villkorsvariabler och init-satser deklarerar lån och
    // get_if-pekare som villkor och kropp använder.
    if (const auto* is = dyn_cast<IfStmt>(s)) {
      // STN-143: `if consteval` har inget villkor; båda grenarna granskas.
      if (is->isConsteval())
        return inOrder([&] { return stmt(is->getThen()); }, [&] { return stmt(is->getElse()); });
      return inOrder([&] { return decls(is->getInit()); },
                     [&] { return decls(is->getConditionVariableDeclStmt()); },
                     // Hela villkoret får vara ett anrop med sidoeffekt: det
                     // utvärderas en gång, före grenarna, som en sats.
                     [&] { return condition(is->getCond()); }, [&] { return stmt(is->getThen()); },
                     [&] { return stmt(is->getElse()); });
    }
    // Som i if får hela villkoret vara ett anrop med sidoeffekt. Det
    // utvärderas helt före varje varv, som en sats först i loopen.
    if (const auto* ws = dyn_cast<WhileStmt>(s))
      return inOrder([&] { return decls(ws->getConditionVariableDeclStmt()); },
                     [&] { return condition(ws->getCond()); }, [&] { return stmt(ws->getBody()); });
    if (const auto* d = dyn_cast<DoStmt>(s))
      return inOrder([&] { return stmt(d->getBody()); }, [&] { return expr(d->getCond()); });
    if (const auto* fs = dyn_cast<ForStmt>(s))
      return inOrder([&] { return decls(fs->getInit()); },
                     [&] { return decls(fs->getConditionVariableDeclStmt()); },
                     [&] {
                       if (auto in = inputExpr(fs->getCond())) return inputStatement(*in);  // STN-171
                       if (hasInputOperand(fs->getCond())) return inputOperands(fs->getCond());
                       return expr(fs->getCond());
                     }, [&] { return exprStmt(fs->getInc()); },
                     [&] { return stmt(fs->getBody()); });
    if (const auto* ss = dyn_cast<SwitchStmt>(s))
      return inOrder([&] { return decls(ss->getInit()); },
                     [&] { return decls(ss->getConditionVariableDeclStmt()); },
                     [&] { return expr(ss->getCond()); }, [&] { return stmt(ss->getBody()); });
    if (const auto* c = dyn_cast<CaseStmt>(s))
      return inOrder([&] { return expr(c->getLHS()); }, [&] { return expr(c->getRHS()); },
                     [&] { return stmt(c->getSubStmt()); });
    if (const auto* d = dyn_cast<DefaultStmt>(s)) return stmt(d->getSubStmt());
    if (const auto* rf = dyn_cast<CXXForRangeStmt>(s)) return rangeFor(*rf);
    if (const auto* ts = dyn_cast<CXXTryStmt>(s)) return tryStmt(*ts);

    return std::string("unsupported statement: ") + s->getStmtClassName();
  }

  // STN-175: en undantagstyp som en hanterare får fånga.
  static bool catchableType(const CXXRecordDecl& rd) {
    static const std::set<std::string> allowed = {
        "std::exception",    "std::bad_alloc",     "std::logic_error",      "std::domain_error",
        "std::invalid_argument", "std::length_error", "std::out_of_range", "std::runtime_error",
        "std::range_error",  "std::overflow_error", "std::underflow_error"};
    if (rd.getASTContext().getSourceManager().isInSystemHeader(rd.getLocation()) && allowed.contains(rd.getQualifiedNameAsString()))
      return true;
    return ownException(&rd);  // the thrower checked the class
  }

  // STN-175: std::exception i översättningsenheten (för catch (...)), eller
  // basen std::exception till en fångad typ.
  static const CXXRecordDecl* stdException(const CXXRecordDecl* rd, const ASTContext& ctx) {
    if (rd != nullptr) {
      std::vector<const CXXRecordDecl*> todo{rd};
      while (!todo.empty()) {
        const CXXRecordDecl* r = todo.back();
        todo.pop_back();
        if (r->getQualifiedNameAsString() == "std::exception") return r->getDefinition();
        if (r->hasDefinition())
          for (const CXXBaseSpecifier& b : r->getDefinition()->bases())
            if (const CXXRecordDecl* base = b.getType()->getAsCXXRecordDecl()) todo.push_back(base);
      }
      return nullptr;
    }
    auto& c = const_cast<ASTContext&>(ctx);
    for (const NamedDecl* ns : c.getTranslationUnitDecl()->lookup(&c.Idents.get("std")))
      if (const auto* n = dyn_cast<NamespaceDecl>(ns))
        for (const NamedDecl* d : n->lookup(&c.Idents.get("exception")))
          if (const auto* r = dyn_cast<CXXRecordDecl>(d); r != nullptr && r->getDefinition() != nullptr)
            return r->getDefinition();
    return nullptr;
  }

  // STN-175: `e.what()` på en hanterares undantagsobjekt. Anropet är
  // virtuellt och objektet kan vara av en egen klass som betrodd kod kastat:
  // dispatch till std::exception::what (varje override i källorna ska vara
  // Stone). Det läser bara objektet (const, noexcept). nullopt: inte ett sådant anrop.
  std::optional<Reason> caughtWhat(const Expr* e) {
    const auto* mc = dyn_cast<CXXMemberCallExpr>(e);
    const CXXMethodDecl* md = mc != nullptr ? mc->getMethodDecl() : nullptr;
    if (md == nullptr || md->getNameAsString() != "what" || mc->getNumArgs() != 0) return std::nullopt;
    const auto* dr = dyn_cast<DeclRefExpr>(mc->getImplicitObjectArgument()->IgnoreParenImpCasts());
    const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    if (vd == nullptr || !caughtNames_.contains(vd)) return std::nullopt;
    const CXXRecordDecl* ex = stdException(md->getParent(), types_.context());
    const CXXMethodDecl* what = nullptr;
    if (ex != nullptr)
      for (const CXXMethodDecl* m : ex->methods())
        if (m->getNameAsString() == "what") what = m;
    if (what == nullptr) return Reason("calls what() on the caught exception, whose base std::exception is not known (STN-175)");
    return recordCallee(*what, true);
  }

  // STN-175: ett try-block med hanterare för std:s undantag.
  Reason tryStmt(const CXXTryStmt& ts) {
    for (unsigned i = 0; i < ts.getNumHandlers(); ++i) {
      const CXXCatchStmt* h = ts.getHandler(i);
      const VarDecl* ev = h->getExceptionDecl();
      const CXXRecordDecl* caught = nullptr;
      if (ev != nullptr) {
        QualType t = ev->getType();
        const auto* ref = t->getAs<LValueReferenceType>();
        QualType e = ref != nullptr ? ref->getPointeeType() : t;
        caught = e->getAsCXXRecordDecl();
        std::string name = e.getUnqualifiedType().getAsString();
        if (caught == nullptr || !catchableType(*caught))
          return "catches " + name + " (STN-175: only std::exception, the <stdexcept> types, std::bad_alloc and classes derived from them)";
        if (ref == nullptr) return "catches " + name + " by value (STN-175: catch (const E&) or catch (...))";
        if (!e.isConstQualified() || e.isVolatileQualified())
          return "catches " + name + " by non-const reference (STN-175: catch (const E&) or catch (...))";
      }
      // Undantagsobjektet förstörs när hanteraren slutar, och e.what() är
      // virtuell: objektet kan vara av en egen klass som betrodd kod kastat.
      // Det är dispatch, som genom en port (STN-55).
      if (const CXXRecordDecl* ex = stdException(caught, types_.context()))
        if (const CXXDestructorDecl* d = ex->getDestructor())
          if (auto r = recordCallee(*d, true)) return r;
    }
    if (auto r = unassignedAcrossTry(ts)) return r;
    if (auto r = stmt(ts.getTryBlock())) return r;
    for (unsigned i = 0; i < ts.getNumHandlers(); ++i) {
      const CXXCatchStmt* h = ts.getHandler(i);
      if (const VarDecl* ev = h->getExceptionDecl()) caughtNames_.insert(ev);
      if (auto r = stmt(h->getHandlerBlock())) return r;
    }
    return std::nullopt;
  }

  // STN-17, STN-175: en lokal utan värde som tilldelas i try-blocket kan
  // vara otilldelad i hanteraren och efter try-satsen (ett undantag kan komma
  // före tilldelningen). Den får inte användas där.
  Reason unassignedAcrossTry(const CXXTryStmt& ts) const {
    std::set<const VarDecl*> inTry;
    std::function<void(const Stmt*)> refs = [&](const Stmt* x) {
      if (x == nullptr) return;
      if (const auto* dr = dyn_cast<DeclRefExpr>(x))
        if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl());
            vd != nullptr && vd->hasLocalStorage() && !isa<ParmVarDecl>(vd) && !isInitialized(*vd))
          inTry.insert(vd);
      for (const Stmt* c : x->children()) refs(c);
    };
    refs(ts.getTryBlock());
    std::erase_if(inTry, [&](const VarDecl* vd) {  // deklarerade i try-blocket
      const SourceManager& sm = types_.context().getSourceManager();
      return !sm.isBeforeInTranslationUnit(vd->getLocation(), ts.getBeginLoc());
    });
    if (inTry.empty() || analysed_ == nullptr || analysed_->getBody() == nullptr) return std::nullopt;
    const SourceManager& sm = types_.context().getSourceManager();
    std::optional<std::string> found;
    std::function<void(const Stmt*)> after = [&](const Stmt* x) {
      if (x == nullptr || found) return;
      if (const auto* dr = dyn_cast<DeclRefExpr>(x))
        if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl()); vd != nullptr && inTry.contains(vd) &&
                                                                (sm.isBeforeInTranslationUnit(ts.getTryBlock()->getEndLoc(),
                                                                                              dr->getLocation())))
          found = "local variable '" + localName(*vd) +
                  "' may be read before it is assigned: it is assigned in the try block at line " +
                  std::to_string(sm.getSpellingLineNumber(ts.getBeginLoc())) +
                  ", and an exception may come first (STN-17, STN-175)";
      for (const Stmt* c : x->children()) after(c);
    };
    after(analysed_->getBody());
    return found;
  }

  // STN-83: `throw std::length_error("...");` som egen sats: funktionen
  // avslutas utan att returnera. Bara undantagstyperna i <stdexcept> med en
  // strängliteral; konstruktorn registreras som antagandet "throws <typ>".
  // `throw` i ett uttryck, omkastning och egna typer avvisas (STN-13).
  // std::string (std::basic_string of char) from a system header, cv ignored.
  static bool stdString(QualType t) {
    t = t.getNonReferenceType().getCanonicalType().getUnqualifiedType();
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
    if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::basic_string" ||
        !spec->getASTContext().getSourceManager().isInSystemHeader(spec->getLocation()))
      return false;
    const TemplateArgument& ch = spec->getTemplateArgs()[0];
    return ch.getKind() == TemplateArgument::Type && ch.getAsType()->isSpecificBuiltinType(BuiltinType::Char_S);
  }

  // The argument of a <stdexcept> constructor: a string literal, or a
  // std::string when the parameter is one (the message is copied).
  Reason messageArgument(const CXXConstructorDecl& ctor, const Expr* arg, const std::string& type) {
    if (isa<StringLiteral>(arg->IgnoreParenImpCasts())) return std::nullopt;
    QualType param = ctor.getParamDecl(0)->getType().getNonReferenceType();
    if (!stdString(param) || !stdString(arg->getType()))
      return "the argument of " + type + " must be a string literal or a std::string";
    markRead(arg);
    return expr(arg);
  }

  // `throw E(args);` with E an exception class of the program's own
  // (OwnException.hpp). Its fields are value types; its constructor,
  // destructor and what() are calls (Stone only if they are); an inherited
  // <stdexcept> constructor takes a message as above.
  Reason throwOwn(const CXXConstructExpr& ce, const CXXRecordDecl& rd) {
    std::string type = rd.getQualifiedNameAsString();
    Reason bad;
    forOwnClasses(&rd, [&](const CXXRecordDecl& c) {
      if (bad) return;
      for (const FieldDecl* f : c.fields())
        if (auto w = types_.whyNotValue(f->getType())) {
          bad = "throws " + type + ", whose field '" + f->getNameAsString() + "' is not a value type" + *w;
          return;
        }
      for (const CXXMethodDecl* m : c.methods())
        if (m->getNameAsString() == "what" && m->isUserProvided())
          if (auto r = recordCallee(*m)) {
            bad = r;
            return;
          }
    });
    if (bad) return bad;
    const CXXConstructorDecl* ctor = ce.getConstructor();
    if (ctor->isInheritingConstructor()) {
      const CXXConstructorDecl* base = ctor->getInheritedConstructor().getConstructor();
      if (base == nullptr || !stdExceptionType(*base->getParent()) || ce.getNumArgs() != 1)
        return "throws " + type + " with an inherited constructor that does not take a message (STN-83)";
      if (auto r = messageArgument(*base, ce.getArg(0), type)) return r;
      for (const CXXConstructorDecl* c : {base, ctor})
        if (std::string usr = usrOf(*c); !usr.empty())
          callees_.emplace(usr, Callee{displayName(*c), "throws " + type, true, ""});
      if (auto r = recordUserCode(*ctor)) return r;  // default member initialisers
    } else {
      if (ctor->isCopyOrMoveConstructor()) return "throws a copy of " + type + " (STN-83: construct it in the throw)";
      if (auto r = recordCallee(*ctor)) return r;
      for (const Expr* arg : ce.arguments()) {
        markRead(arg);
        if (auto r = expr(arg)) return r;
      }
    }
    if (const CXXDestructorDecl* d = rd.getDestructor()) {
      if (d->isUserProvided()) {
        if (auto r = recordCallee(*d)) return r;
      } else {
        if (std::string usr = usrOf(*d); !usr.empty()) callees_.emplace(usr, Callee{displayName(*d), "throws " + type, true, ""});
        if (auto r = recordUserCode(*d)) return r;  // the fields' destructors
      }
    }
    callees_.emplace("throws:" + type, Callee{type, "throws " + type, true, ""});
    return std::nullopt;
  }

  Reason throwStmt(const CXXThrowExpr& te) {
    static const std::set<std::string> allowed = {
        "std::logic_error",  "std::domain_error", "std::invalid_argument", "std::length_error",
        "std::out_of_range", "std::runtime_error", "std::range_error",     "std::overflow_error",
        "std::underflow_error"};
    const Expr* op = te.getSubExpr();
    if (op == nullptr) return std::string("rethrow (throw;) (STN-175: a handler may throw a <stdexcept> type, not rethrow)");
    for (;;) {
      op = op->IgnoreParens();
      if (const auto* x = dyn_cast<MaterializeTemporaryExpr>(op)) op = x->getSubExpr();
      else if (const auto* x = dyn_cast<CXXBindTemporaryExpr>(op)) op = x->getSubExpr();
      else if (const auto* x = dyn_cast<CXXFunctionalCastExpr>(op)) op = x->getSubExpr();
      else if (const auto* x = dyn_cast<ImplicitCastExpr>(op)) op = x->getSubExpr();
      else break;
    }
    const auto* ce = dyn_cast<CXXConstructExpr>(op);
    const CXXRecordDecl* rd = ce != nullptr ? ce->getConstructor()->getParent() : nullptr;
    std::string type = rd != nullptr ? rd->getQualifiedNameAsString() : "";
    if (rd != nullptr && ownException(rd)) return throwOwn(*ce, *rd);
    if (!allowed.contains(type))
      return std::string("throws something other than a <stdexcept> type with a string literal");
    if (ce->getNumArgs() != 1) return "the argument of " + type + " must be a string literal or a std::string";
    // [std.exceptions]: the constructor from const string& copies the
    // message; building or copying it may throw std::bad_alloc, as any string
    // operation. The argument is an ordinary expression.
    if (auto r = messageArgument(*ce->getConstructor(), ce->getArg(0), type)) return r;
    std::string usr = usrOf(*ce->getConstructor());
    if (usr.empty()) return std::string("throws (no USR)");
    callees_.emplace(usr, Callee{type + "::" + rd->getNameAsString(), "throws " + type, true, ""});
    if (const CXXDestructorDecl* d = rd->getDestructor())
      if (std::string du = usrOf(*d); !du.empty()) callees_.emplace(du, Callee{displayName(*d), "throws " + type, true, ""});
    return std::nullopt;
  }

  // for (T& x : v): v är en std::vector som är en väg. Behållaren är lånad
  // under hela loopen (iteratorerna får inte ogiltigförklaras); x är ett
  // element (öppen väg via x) eller en kopia.
  // En variabel med statisk lagring som staticVariable godtar (constexpr
  // eller const med konstant initiering).
  bool constantTable(const Expr* e) const {
    const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParens());
    const auto* vd = dr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    return vd != nullptr && !vd->hasLocalStorage() && !staticVariable(*vd);
  }

  // Ett anrop (inte en operator på en vy) vars resultat är en const T&.
  static bool returnsConstRef(const Expr* e) {
    const auto* call = dyn_cast<CallExpr>(e->IgnoreImplicit()->IgnoreParens());
    const FunctionDecl* f = call ? call->getDirectCallee() : nullptr;
    if (f == nullptr || !call->isLValue()) return false;
    const auto* ref = f->getReturnType()->getAs<LValueReferenceType>();
    return ref != nullptr && ref->getPointeeType().isConstQualified();
  }

  // Ett intervall som är en temporär: ett prvalue, eller ett fält (.) i en.
  static bool temporaryRange(const Expr* e) {
    for (;;) {
      e = e->IgnoreParens();
      if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
      else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
      else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
      else if (const auto* c = dyn_cast<ImplicitCastExpr>(e); c != nullptr && c->getCastKind() == CK_NoOp)
        e = c->getSubExpr();
      else break;
    }
    if (e->isPRValue()) return true;
    const auto* m = dyn_cast<MemberExpr>(e);
    return m != nullptr && !m->isArrow() && isa<FieldDecl>(m->getMemberDecl()) && temporaryRange(m->getBase());
  }

  // STN-174: std::filesystem::directory_iterator
  // och recursive_directory_iterator. Kopior delar position
  // ([fs.class.directory.iterator]), så de godtas bara som intervallet i en
  // range-for, byggda i intervalluttrycket och aldrig namngivna.
  static bool directoryIterator(const CXXRecordDecl& rd) {
    std::string n = rd.getQualifiedNameAsString();
    return n == "std::filesystem::directory_iterator" || n == "std::filesystem::recursive_directory_iterator" ||
           n == "std::filesystem::__cxx11::directory_iterator" ||
           n == "std::filesystem::__cxx11::recursive_directory_iterator";
  }

  Reason directoryLoop(const CXXForRangeStmt& rf, const CXXRecordDecl& rd) {
    const Expr* range = rf.getRangeInit()->IgnoreImplicit();
    if (const auto* fc = dyn_cast<CXXFunctionalCastExpr>(range)) range = fc->getSubExpr()->IgnoreImplicit();
    if (!isa<CXXConstructExpr>(range) || !inSystemHeader(*cast<CXXConstructExpr>(range)->getConstructor()))
      return "range-for over a " + rd.getNameAsString() +
             " that is not constructed in the range expression (copies share their position, STN-174)";
    for (const Expr* arg : cast<CXXConstructExpr>(range)->arguments())
      if (auto r = expr(arg)) return r;
    if (auto r = recordCallee(*cast<CXXConstructExpr>(range)->getConstructor())) return r;
    // begin(it), end(it), it != end, ++it och *it: betrodda std-anrop.
    for (const Stmt* part : {static_cast<const Stmt*>(rf.getBeginStmt()), static_cast<const Stmt*>(rf.getEndStmt()),
                             static_cast<const Stmt*>(rf.getCond()), static_cast<const Stmt*>(rf.getInc()),
                             static_cast<const Stmt*>(rf.getLoopVarStmt())}) {
      std::vector<const FunctionDecl*> calls;
      std::function<void(const Stmt*)> find = [&](const Stmt* st) {
        if (st == nullptr) return;
        if (const auto* c = dyn_cast<CallExpr>(st); c != nullptr && c->getDirectCallee() != nullptr)
          calls.push_back(c->getDirectCallee());
        if (const auto* c = dyn_cast<CXXConstructExpr>(st); c != nullptr && !c->getConstructor()->isTrivial())
          calls.push_back(c->getConstructor());
        if (const auto* ds = dyn_cast<DeclStmt>(st))
          for (const Decl* d : ds->decls())
            if (const auto* v = dyn_cast<VarDecl>(d)) find(v->getInit());
        for (const Stmt* k : st->children()) find(k);
      };
      find(part);
      for (const FunctionDecl* f : calls) {
        if (!inSystemHeader(*f)) return "range-for over a " + rd.getNameAsString() + " calls the program's code";
        if (auto r = recordCallee(*f)) return r;
      }
    }
    const VarDecl* var = rf.getLoopVariable();
    QualType vt = var->getType();
    const auto* ref = vt->getAs<LValueReferenceType>();
    if (vt->isRValueReferenceType()) return "range-for variable '" + var->getNameAsString() + "' is T&&";
    if (ref != nullptr && !ref->getPointeeType().isConstQualified())
      return "range-for variable '" + var->getNameAsString() + "' is a non-const reference";
    if (auto w = types_.whyNotValue(ref ? ref->getPointeeType() : vt))
      return "range-for variable '" + var->getNameAsString() + "' has type " + types_.typeName(vt) + *w;
    return stmt(rf.getBody());
  }

  // a view built in the range of a range-for: std::views::iota(a, b)
  // over integers, or a container named by a path followed by views::filter,
  // transform, reverse, take and drop. The view lives as long as the loop.
  struct ViewChain {
    const Expr* base = nullptr;              // the container; null for iota
    std::vector<const Expr*> callables;      // filter/transform arguments
    std::vector<const Expr*> counts;         // iota bounds, take/drop counts
    // preconditions of the view ([range.iota.view]: a <= b;
    // [range.take.view], [range.drop.view]: n >= 0). lo null means 0.
    struct Precondition {
      std::string what;
      const Expr* lo;
      const Expr* hi;
    };
    std::vector<Precondition> preconditions;
    bool filter = false;  // a filter_view in the chain
  };

  static const Expr* peel(const Expr* e) {
    for (;;) {
      e = e->IgnoreImplicit();
      if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
      else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
      else if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
      else return e;
    }
  }

  // The std::ranges::views object an expression names (`std::views::filter`).
  static std::string viewObject(const Expr* e) {
    const auto* dr = dyn_cast<DeclRefExpr>(peel(e));
    const auto* vd = dr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    if (vd == nullptr || !vd->getASTContext().getSourceManager().isInSystemHeader(vd->getLocation())) return "";
    std::string n = vd->getQualifiedNameAsString();
    return n.starts_with("std::ranges::views::") ? n.substr(20) : "";
  }

  static bool integral(const Expr* e) { return e->getType()->isIntegerType() && !e->getType()->isBooleanType(); }

  bool viewChain(const Expr* e, ViewChain& vc) {
    e = peel(e);
    const auto* oc = dyn_cast<CXXOperatorCallExpr>(e);
    if (oc == nullptr) return false;
    if (oc->getOperator() == OO_Call) {
      if (viewObject(oc->getArg(0)) != "iota" || oc->getNumArgs() != 3) return false;
      if (!integral(oc->getArg(1)) || !integral(oc->getArg(2))) return false;
      vc.counts.push_back(oc->getArg(1));
      vc.counts.push_back(oc->getArg(2));
      vc.preconditions.push_back({"views::iota(a, b) with a <= b", oc->getArg(1), oc->getArg(2)});
      return true;
    }
    if (oc->getOperator() != OO_Pipe || oc->getNumArgs() != 2 || oc->getDirectCallee() == nullptr ||
        !inSystemHeader(*oc->getDirectCallee()))
      return false;
    const Expr* adaptor = peel(oc->getArg(1));
    if (viewObject(adaptor) == "reverse") {
      // nothing to check
    } else if (const auto* call = dyn_cast<CXXOperatorCallExpr>(adaptor);
               call != nullptr && call->getOperator() == OO_Call && call->getNumArgs() == 2) {
      std::string what = viewObject(call->getArg(0));
      if (what == "filter" || what == "transform") {
        vc.callables.push_back(call->getArg(1));
        vc.filter = vc.filter || what == "filter";
      } else if ((what == "take" || what == "drop") && integral(call->getArg(1))) {
        vc.counts.push_back(call->getArg(1));
        vc.preconditions.push_back({"views::" + what + "(n) with n >= 0", nullptr, call->getArg(1)});
      }
      else return false;
    } else {
      return false;
    }
    const Expr* left = oc->getArg(0);
    if (viewChain(left, vc)) return vc.base != nullptr;
    left = left->IgnoreParenImpCasts();
    if (!left->isGLValue() || !pathOf(left)) return false;
    vc.base = left;
    return true;
  }

  // the callables of a view: a lambda (or a local lambda) that takes its
  // parameters by value or const&, satisfies STN-40, and writes nothing it
  // captures by reference. The loop calls it while it runs.
  Reason viewCallables(const ViewChain& vc) {
    for (const Expr* a : vc.callables) {
      const LambdaExpr* le = lambdaArgument(a);
      if (le == nullptr) {
        // a function name (`views::transform(twice)`), as for the
        // algorithms: the function is a callee, and it takes its parameters
        // by value or const& (it only reads the elements).
        const Expr* bare = peel(a);
        const FunctionDecl* named = nullptr;
        if (const auto* dr = dyn_cast<DeclRefExpr>(bare)) named = dyn_cast<FunctionDecl>(dr->getDecl());
        else named = functionName(bare);
        if (named != nullptr && !(isa<CXXMethodDecl>(named) && cast<CXXMethodDecl>(named)->isInstance())) {
          for (const ParmVarDecl* p : named->parameters()) {
            const auto* ref = p->getType()->getAs<LValueReferenceType>();
            if (p->getType()->isRValueReferenceType() || (ref != nullptr && !ref->getPointeeType().isConstQualified()))
              return "function '" + named->getNameAsString() + "' of a view takes a parameter by non-const reference";
          }
          if (auto r = recordCallee(*named)) return r;
          continue;
        }
        const VarDecl* f = lambdaVar(peel(a)->IgnoreImplicit());
        if (const auto* ce = dyn_cast<CXXConstructExpr>(peel(a)); f == nullptr && ce != nullptr && ce->getNumArgs() == 1)
          f = lambdaVar(ce->getArg(0));
        if (f == nullptr) return std::string("view argument that is not a lambda");
        le = lambdas_.at(f);
      } else if (auto r = captures(*le)) {
        return r;
      }
      if (!readingLambda(a)) return std::string("lambda of a view takes a parameter by non-const reference");
      std::vector<const CXXMethodDecl*> ops;
      const CXXRecordDecl* cls = le->getLambdaClass();
      if (const FunctionTemplateDecl* t = cls->getDependentLambdaCallOperator()) {
        for (const FunctionDecl* sp : t->specializations())
          if (const auto* m = dyn_cast<CXXMethodDecl>(sp)) ops.push_back(m);
      } else if (const CXXMethodDecl* m = cls->getLambdaCallOperator()) {
        ops.push_back(m);
      }
      if (ops.empty()) return std::string("lambda of a view without an instantiated call operator");
      for (const CXXMethodDecl* op : ops) {
        const LambdaBody& body = lambdaBody(*op);
        if (body.reason) return "in lambda of a view: " + *body.reason;
        for (const VarDecl* w : body.written)
          return "lambda of a view writes '" + w->getNameAsString() + "', captured by reference";
      }
    }
    for (const Expr* n : vc.counts) {
      markRead(n);
      if (auto r = expr(n)) return r;
    }
    return std::nullopt;
  }

  // The std calls and non-trivial constructions in s, outside lambdas: the
  // view's own code.
  static void viewCalls(const Stmt* st, std::vector<const FunctionDecl*>& calls) {
    if (st == nullptr || isa<LambdaExpr>(st)) return;
    if (const auto* c = dyn_cast<CallExpr>(st); c != nullptr && c->getDirectCallee() != nullptr)
      calls.push_back(c->getDirectCallee());
    if (const auto* c = dyn_cast<CXXConstructExpr>(st); c != nullptr && !c->getConstructor()->isTrivial())
      calls.push_back(c->getConstructor());
    if (const auto* ds = dyn_cast<DeclStmt>(st))
      for (const Decl* d : ds->decls())
        if (const auto* v = dyn_cast<VarDecl>(d)) viewCalls(v->getInit(), calls);
    for (const Stmt* k : st->children()) viewCalls(k, calls);
  }

  // the preconditions of a view, checked when both sides are constants;
  // otherwise an assumption in the verdict, left to Silver as an index is.
  Reason viewPreconditions(const ViewChain& vc, const std::string& where) {
    for (const ViewChain::Precondition& p : vc.preconditions) {
      Expr::EvalResult lo, hi;
      bool known = p.hi->EvaluateAsInt(hi, types_.context()) &&
                   (p.lo == nullptr || p.lo->EvaluateAsInt(lo, types_.context()));
      if (known) {
        llvm::APSInt low = p.lo != nullptr ? lo.Val.getInt() : llvm::APSInt::get(0);
        if (llvm::APSInt::compareValues(low, hi.Val.getInt()) > 0) return where + " against " + p.what;
        continue;
      }
      callees_.emplace("precondition:" + p.what, Callee{p.what, "precondition " + p.what, true, ""});
    }
    return std::nullopt;
  }

  // a view built as an argument of a std call whose result is a
  // number or a bool (`std::ranges::distance(v | std::views::filter(even))`,
  // `std::ranges::count_if(v | std::views::take(3), odd)`). The view is a
  // temporary that lives for the call, as in a range-for: its callables,
  // preconditions and own code are checked as there, with the trust prefix
  // view-argument:. Nothing the call returns can point into the view. The
  // arguments accepted here are skipped by expr.
  Reason viewArguments(const Expr* e) {
    const auto* call = dyn_cast<CallExpr>(e);
    const FunctionDecl* callee = call != nullptr ? call->getDirectCallee() : nullptr;
    if (callee == nullptr || !inSystemHeader(*callee)) return std::nullopt;
    QualType rt = call->getType().getCanonicalType();
    if (!(rt->isIntegerType() || rt->isBooleanType()) || rt->isEnumeralType()) return std::nullopt;
    for (const Expr* a : call->arguments()) {
      const auto* temp = dyn_cast<MaterializeTemporaryExpr>(a->IgnoreImpCasts());
      if (temp == nullptr) continue;
      ViewChain vc;
      if (!viewChain(temp, vc)) continue;
      if (auto r = viewCallables(vc)) return r;
      if (auto r = viewPreconditions(vc, "a view argument")) return r;
      // As the range-for variable: the call's own code-running arguments
      // only read what the view gives them (a filter_view must not be
      // written through, [range.filter.iterator]).
      // (A niebloid's object, `std::ranges::distance` itself, is no argument.)
      unsigned first = isa<CXXOperatorCallExpr>(call) && isa<CXXMethodDecl>(callee) ? 1 : 0;
      for (unsigned i = first; i < call->getNumArgs(); ++i)
        if (const Expr* other = call->getArg(i); other != a && !isa<CXXDefaultArgExpr>(other->IgnoreImplicit()) && callable(other) &&
            !readingCallable(other))
          return "a view argument with a callable that may write its elements" +
                 std::string(vc.filter ? ": writes through a filter_view (the predicate must keep holding, "
                                         "[range.filter.iterator])"
                                       : "");
      std::vector<const FunctionDecl*> calls;
      viewCalls(temp, calls);
      viewArgument_ = true;
      for (const FunctionDecl* f : calls) {
        if (!inSystemHeader(*f)) {
          viewArgument_ = false;
          return std::string("a view argument calls the program's code");
        }
        if (auto r = recordCallee(*f)) {
          viewArgument_ = false;
          return r;
        }
      }
      viewArgument_ = false;
      if (vc.base != nullptr) {
        markRead(vc.base);
        if (auto r = expr(vc.base)) return r;
      }
      viewArgs_.insert(temp);
    }
    return std::nullopt;
  }

  Reason rangeFor(const CXXForRangeStmt& rf) {
    // STN-35: the init statement (`for (auto v = make(); int x : v)`) runs
    // once before the loop, as a statement of its own in a block around it.
    if (const Stmt* init = rf.getInit())
      if (auto r = stmt(init)) return r;
    if (auto r = destroyed(rf.getLoopVariable()->getType())) return r;  // STN-68: varje varv
    const Expr* range = rf.getRangeInit();
    if (ViewChain vc; viewChain(range, vc)) {
      if (auto r = viewCallables(vc)) return r;
      // a precondition of a view is checked when both sides are
      // constants; otherwise it is an assumption in the verdict, left to
      // Silver as an index is.
      for (const ViewChain::Precondition& p : vc.preconditions) {
        Expr::EvalResult lo, hi;
        bool known = p.hi->EvaluateAsInt(hi, types_.context()) &&
                     (p.lo == nullptr || p.lo->EvaluateAsInt(lo, types_.context()));
        if (known) {
          llvm::APSInt low = p.lo != nullptr ? lo.Val.getInt() : llvm::APSInt::get(0);
          if (llvm::APSInt::compareValues(low, hi.Val.getInt()) > 0) return "range-for over a view against " + p.what;
          continue;
        }
        callees_.emplace("precondition:" + p.what, Callee{p.what, "precondition " + p.what, true, ""});
      }
      // The view's code: building it, begin, end, ++, != and * on its
      // iterators. Each is a std call that the trust list must name.
      std::vector<const FunctionDecl*> calls;
      std::function<void(const Stmt*)> find = [&](const Stmt* st) {
        if (st == nullptr || isa<LambdaExpr>(st)) return;
        if (const auto* c = dyn_cast<CallExpr>(st); c != nullptr && c->getDirectCallee() != nullptr)
          calls.push_back(c->getDirectCallee());
        if (const auto* c = dyn_cast<CXXConstructExpr>(st); c != nullptr && !c->getConstructor()->isTrivial())
          calls.push_back(c->getConstructor());
        if (const auto* ds = dyn_cast<DeclStmt>(st))
          for (const Decl* d : ds->decls())
            if (const auto* v = dyn_cast<VarDecl>(d)) find(v->getInit());
        for (const Stmt* k : st->children()) find(k);
      };
      for (const Stmt* part : {static_cast<const Stmt*>(rf.getRangeStmt()), static_cast<const Stmt*>(rf.getBeginStmt()),
                               static_cast<const Stmt*>(rf.getEndStmt()), static_cast<const Stmt*>(rf.getCond()),
                               static_cast<const Stmt*>(rf.getInc()), static_cast<const Stmt*>(rf.getLoopVarStmt())})
        find(part);
      viewRangeFor_ = true;
      for (const FunctionDecl* f : calls) {
        if (!inSystemHeader(*f)) {
          viewRangeFor_ = false;
          return std::string("range-for over a view calls the program's code");
        }
        if (auto r = recordCallee(*f)) {
          viewRangeFor_ = false;
          return r;
        }
      }
      viewRangeFor_ = false;
      const VarDecl* var = rf.getLoopVariable();
      QualType vt = var->getType();
      const auto* ref = vt->getAs<LValueReferenceType>();
      if (vt->isRValueReferenceType() || (ref != nullptr && !ref->getPointeeType().isConstQualified()))
        return "range-for variable '" + var->getNameAsString() + "' over a view is not a value or const&" +
               std::string(vc.filter ? ": writes through a filter_view (the predicate must keep holding, "
                                       "[range.filter.iterator])"
                                     : "");
      if (auto w = types_.whyNotValue(ref ? ref->getPointeeType() : vt))
        return "range-for variable '" + var->getNameAsString() + "' has type " + types_.typeName(vt) + *w;
      if (vc.base == nullptr) return stmt(rf.getBody());
      range = vc.base;
    }
    const CXXRecordDecl* rd = range->getType()->getAsCXXRecordDecl();
    if (rd != nullptr && directoryIterator(*rd)) return directoryLoop(rf, *rd);
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rd);
    // En vy (lånevärde, t.ex. std::span): lånemodellen håller det den lånar
    // levande genom loopen.
    // En betrodd std::string_view är både värdetyp (trust-filen) och vy
    // ([[gsl::Pointer]]): loopen går över det den lånar.
    bool span = types_.isLoanValue(range->getType()) &&
                (!types_.isValueType(range->getType()) || (rd != nullptr && TypeRules::isGslPointerRecord(*rd)));
    std::string tmpl = spec ? spec->getSpecializedTemplate()->getQualifiedNameAsString() : "";
    bool sequence = tmpl == "std::vector" || tmpl == "std::array" || tmpl == "std::list" || tmpl == "std::deque" ||
                    tmpl == "std::forward_list" ||
                    (tmpl == "std::basic_string" && spec->getTemplateArgs()[0].getAsType()->isCharType());
    // the multi and unordered variants as map and set (elements are
    // pair<const K, V> or K; no element moves while the loop runs).
    bool mapLike = tmpl == "std::map" || tmpl == "std::multimap" || tmpl == "std::unordered_map" ||
                   tmpl == "std::unordered_multimap";
    // a flat_set keeps its keys in a sorted container; the loop reads
    // them through const iterators. (Not flat_map: its elements are pairs of
    // references, made on the fly.)
    bool associative = mapLike || tmpl == "std::set" || tmpl == "std::multiset" || tmpl == "std::unordered_set" ||
                       tmpl == "std::unordered_multiset" || tmpl == "std::flat_set" || tmpl == "std::flat_multiset";
    // STN-75: en ägd array som namnges direkt; loopen går över dess element
    // (inga anrop: början och slut är adresser i arrayen).
    bool array = isOwnedArrayName(range);
    if (!span && !sequence && !associative && !array)
      return "range-for over " + types_.typeName(range->getType()) +
             " (expected std::vector, std::array, std::list, std::forward_list, std::deque, std::string, std::map, "
             "std::set, a view or an array)";
    std::optional<Path> container = pathOf(range);
    // En konstant tabell (statisk lagring, const) har ingen väg, men ändras aldrig.
    bool table = array && !container && constantTable(range);
    // A const container with static storage built by the library's code
    // (dynamicConstGlobal, a static local in constantStatics_): read-only.
    if (!table && !container)
      if (const auto* dr = dyn_cast<DeclRefExpr>(range->IgnoreParens()))
        if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl());
            vd != nullptr && (dynamicConstGlobal(*vd) || constantStatics_.contains(vd)))
          table = true;
    // STN-98: ett anrop som returnerar const T& är ingen temporär. Det lånade
    // (och i C++23 temporärer i intervallet, P2718) håller lånemodellen levande.
    bool returned = !container && !table && returnsConstRef(range);
    // STN-151: en temporär (ett värde, eller ett fält i ett), som __range
    // förlänger till loopens slut; temporärer inuti förlänger C++23 (P2718).
    // Om något dinglar avgör lånemodellen, som ser vilka clang förlänger.
    bool temporary = !container && !table && !returned && temporaryRange(range);
    if (!container && !table && !returned && !temporary)
      return "range-for over a temporary (needs a variable or field)";
    // STN-21: the range is the initializer of a declaration of its
    // own, `auto&& __range = range;` ([stmt.ranged]/1), evaluated whole
    // before begin(), end() and the body: a place for one call with a side
    // effect, as in `auto& e = v[0];`.
    if (auto r = effectAllowed(range)) return r;
    if (!span && !array)
      if (auto w = types_.whyNotValue(range->getType())) return "range-for over a non-value type" + *w;
    if (span)  // begin()/end() på spanen är betrodda anrop
      for (const DeclStmt* ds : {rf.getBeginStmt(), rf.getEndStmt()}) {
        const auto* it = ds ? dyn_cast_or_null<VarDecl>(ds->getSingleDecl()) : nullptr;
        const Expr* init = it ? it->getInit() : nullptr;
        if (const auto* mc = init ? dyn_cast<CXXMemberCallExpr>(init->IgnoreImplicit()) : nullptr)
          if (auto r = recordCallee(*mc->getMethodDecl())) return r;
      }

    const VarDecl* var = rf.getLoopVariable();
    QualType vt = var->getType();
    const auto* ref = vt->getAs<LValueReferenceType>();
    if (vt->isRValueReferenceType()) return "range-for variable '" + var->getNameAsString() + "' is T&&";
    // STN-123: över en const vy med skrivbara element bara läsande: const T&
    // eller en kopia som inte själv är en skrivbar vy.
    if (std::optional<QualType> t = span ? constView(range) : std::nullopt) {
      bool reads = ref != nullptr ? ref->getPointeeType().isConstQualified()
                                  : vt.isConstQualified() || !types_.writableView(vt);
      if (!reads)
        return "range-for variable '" + var->getNameAsString() + "' gives write access through a const " +
               types_.typeName(*t) + " (its const is shallow; only reads are allowed)";
    }
    // STN-72: en loopvariabel som kopia kopieras varje varv.
    if (auto r = copiedBy(var->getInit())) return r;
    // STN-71: över nästlade listor är elementet en inre lista, en vy som
    // lever lika länge som den yttre; bara som const&.
    bool innerList = span && ref != nullptr && ref->getPointeeType().isConstQualified() &&
                     types_.initializerListElement(ref->getPointeeType()).has_value();
    if (innerList) {
      if (auto w = types_.whyNotListElement(ref->getPointeeType()))
        return "range-for variable '" + var->getNameAsString() + "' has type " + types_.typeName(vt) + *w;
    } else if (types_.observingPointer(ref ? ref->getPointeeType() : vt)) {
      // STN-160: elementet är en pekare (`for (const Pass* p : positive)`).
    } else if (auto w = ref != nullptr && ref->getPointeeType()->isConstantArrayType()
                            ? types_.whyNotOwnedArray(ref->getPointeeType())  // en rad i m[N][M]
                            : types_.whyNotValue(ref ? ref->getPointeeType() : vt)) {
      return "range-for variable '" + var->getNameAsString() + "' has type " + types_.typeName(vt) + *w;
    }

    if (associative && ref != nullptr && !ref->getPointeeType().isConstQualified())
      return "range-for over std::map or std::set requires a read-only element reference";

    if (associative) {
      // Bara behållarens egen elementtyp: en implicit konvertering skulle
      // kunna anropa användarkod som den syntetiska loopinitieraren döljer.
      QualType element = ref ? ref->getPointeeType() : vt;
      const auto& ctx = types_.context();
      const auto& args = spec->getTemplateArgs();
      bool exact = ctx.hasSameUnqualifiedType(element, args[0].getAsType());
      if (mapLike) {
        const auto* pair = dyn_cast_or_null<ClassTemplateSpecializationDecl>(element->getAsCXXRecordDecl());
        exact = pair != nullptr && pair->getSpecializedTemplate()->getQualifiedNameAsString() == "std::pair" &&
                ctx.hasSameType(pair->getTemplateArgs()[0].getAsType(), args[0].getAsType().withConst()) &&
                ctx.hasSameType(pair->getTemplateArgs()[1].getAsType(), args[1].getAsType());
      }
      if (!exact) return "range-for over std::map or std::set requires the container's element type";
    }

    const auto* bindings = dyn_cast<DecompositionDecl>(var);
    if (bindings != nullptr) {
      // `const auto& [a, b]` over any range: the element is a
      // std::pair or std::tuple (std::get) or an aggregate (its fields), and
      // the bindings name parts of the element, read only.
      if (ref == nullptr || !ref->getPointeeType().isConstQualified())
        return mapLike ? std::string("range-for structured bindings require const auto& over std::map")
                       : std::string("range-for structured bindings require const auto&");
      for (const BindingDecl* binding : bindings->bindings()) {
        if (auto w = types_.whyNotValue(binding->getType()))
          return "range-for binding '" + binding->getNameAsString() + "' has type " +
                 types_.typeName(binding->getType()) + *w;
        const VarDecl* holding = binding->getHoldingVar();
        if (holding == nullptr) {
          const Expr* e = binding->getBinding();
          const auto* field = e != nullptr ? dyn_cast<MemberExpr>(stripNoOp(e)) : nullptr;
          if (field == nullptr || !isa<FieldDecl>(field->getMemberDecl()))
            return "range-for structured binding '" + binding->getNameAsString() + "' is not a field or a std::get element";
          continue;
        }
        const Expr* init = holding->getInit();
        const auto* get = dyn_cast_or_null<CallExpr>(init ? init->IgnoreImplicit() : nullptr);
        const FunctionDecl* callee = get ? get->getDirectCallee() : nullptr;
        if (callee == nullptr || !inSystemHeader(*callee) || callee->getQualifiedNameAsString() != "std::get")
          return "range-for structured binding does not use std::get";
        if (auto r = recordCallee(*callee)) return r;
      }
    }

    if (ref != nullptr && container) {
      Path element = *container;
      element.open = true;
      refs_[var] = element;
    }
    if (bindings != nullptr)  // över en temporär: en okänd del av loopvariabeln
      for (const BindingDecl* binding : bindings->bindings())
        bindingPaths_.emplace(binding, refs_.contains(var) ? refs_.at(var) : Path{var, {}, "", true});
    Reason r = stmt(rf.getBody());
    if (bindings != nullptr)
      for (const BindingDecl* binding : bindings->bindings()) bindingPaths_.erase(binding);
    return r;
  }

  enum class Mode { value, constRef, mutRef };

  // Ett anrop uppdelat: funktion, ev. objekt (med läge) och argument.
  std::set<const Expr*> handedOver_;  // o.release() direkt till en ny ägare (STN-90)

  struct CallParts {
    const FunctionDecl* callee = nullptr;
    const Expr* object = nullptr;
    bool arrow = false;
    Mode objectMode = Mode::value;
    std::vector<const Expr*> args;
    const Expr* call = nullptr;  // anropsuttrycket (för livslängden av lån), om känt
    bool dispatch = false;       // virtuellt anrop som inte avgörs statiskt
  };

  struct Use {
    const Expr* e;  // nullptr för en fångst (då är path satt)
    Mode mode;
    std::optional<Path> path = std::nullopt;
    // Ett pekarargument som aliasreglerna ser som `*e`: typen är
    // det pekaren pekar på, vägen är path (`&x`) eller okänd.
    bool pointer = false;
  };

  // STN-75: arrayen i a[i], när a är en ägd array som namnges direkt: ett
  // fält, en variabel (lokal, referensparameter eller konstant tabell) eller
  // ett element i en ägd array (m[i][j]). Konverteringen till pekare godtas
  // bara här, som en del av indexeringen.
  const Expr* ownedArrayBase(const ArraySubscriptExpr& subscript) const {
    const auto* cast = dyn_cast<ImplicitCastExpr>(stripNoOp(subscript.getBase()));
    if (cast == nullptr || cast->getCastKind() != CK_ArrayToPointerDecay) return nullptr;
    const Expr* array = stripNoOp(cast->getSubExpr());
    return isOwnedArrayName(array) ? array : nullptr;
  }

  const Expr* constTableBase(const ArraySubscriptExpr& subscript) const {
    const auto* cast = dyn_cast<ImplicitCastExpr>(stripNoOp(subscript.getBase()));
    if (cast == nullptr || cast->getCastKind() != CK_ArrayToPointerDecay) return nullptr;
    const Expr* array = cast->getSubExpr()->IgnoreParens();
    if (const auto* lit = dyn_cast<StringLiteral>(array)) return lit->isOrdinary() ? lit : nullptr;
    const auto* dr = dyn_cast<DeclRefExpr>(stripNoOp(array));
    const auto* vd = dr == nullptr ? nullptr : dyn_cast<VarDecl>(dr->getDecl());
    if (vd == nullptr || !vd->getASTContext().getAsConstantArrayType(vd->getType())) return nullptr;
    return dynamicConstGlobal(*vd) ? dr : nullptr;
  }

  bool isOwnedArrayName(const Expr* e) const {
    e = stripNoOp(e);
    if (!e->isGLValue() || !types_.isOwnedArray(e->getType())) return false;
    if (const auto* m = dyn_cast<MemberExpr>(e)) return isa<FieldDecl>(m->getMemberDecl());
    if (const auto* dr = dyn_cast<DeclRefExpr>(e)) return isa<VarDecl>(dr->getDecl());
    if (const auto* inner = dyn_cast<ArraySubscriptExpr>(e)) return ownedArrayBase(*inner) != nullptr;
    return false;
  }

  std::optional<Path> pathOf(const Expr* e) const {
    e = stripNoOp(e);
    // STN-2: en bas (icke-virtuell) är en del av objektet; vägen är hela
    // objektet (överlappar allt i det).
    if (const auto* c = dyn_cast<ImplicitCastExpr>(e);
        c != nullptr && (c->getCastKind() == CK_UncheckedDerivedToBase || c->getCastKind() == CK_DerivedToBase))
      return pathOf(c->getSubExpr());
    if (const auto* dr = dyn_cast<DeclRefExpr>(e)) {
      if (const auto* binding = dyn_cast<BindingDecl>(dr->getDecl())) {
        auto it = bindingPaths_.find(binding);
        if (it == bindingPaths_.end()) return std::nullopt;
        Path p = it->second;
        p.text = binding->getNameAsString();
        return p;
      }
      const auto* vd = dyn_cast<VarDecl>(dr->getDecl());
      if (vd == nullptr || !vd->hasLocalStorage()) return std::nullopt;
      if (auto it = refs_.find(vd); it != refs_.end()) {  // lokal referens: dess mål
        Path p = it->second;
        p.text = vd->getNameAsString();
        return p;
      }
      return Path{vd, {}, vd->getNameAsString()};
    }
    if (isa<CXXThisExpr>(e)) return Path{nullptr, {}, "*this"};
    // STN-73: (a = b), (a += b): objektet själv.
    if (const auto* call = dyn_cast<CallExpr>(e)) {
      const FunctionDecl* f = call->getDirectCallee();
      const Expr* object = nullptr;
      if (const auto* mc = dyn_cast<CXXMemberCallExpr>(call)) object = mc->getImplicitObjectArgument();
      else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(call); oc != nullptr && oc->getNumArgs() > 0 &&
               isa_and_nonnull<CXXMethodDecl>(f))
        object = oc->getArg(0);
      // STN-76: s[1] med en egen int& operator[]: en väg till hela objektet.
      if (f != nullptr && object != nullptr && (returnsThisChecked(*f) || returnsMemberRefChecked(*f)))
        return pathOf(object);
      // STN-133: m[k] = en okänd del av m (öppen väg), som v[i].
      if (f != nullptr && object != nullptr && types_.libraryInsertingAccessor(*f)) {
        std::optional<Path> p = pathOf(object);
        if (!p) return std::nullopt;
        p->open = true;
        p->text = exprText(e, p->text);
        return p;
      }
    }
    if (const auto* u = dyn_cast<UnaryOperator>(e);  // *this
        u != nullptr && u->getOpcode() == UO_Deref && isa<CXXThisExpr>(stripNoOp(u->getSubExpr())))
      return Path{nullptr, {}, "*this"};
    if (std::optional<Path> owned = owningObjectPath(e, false)) return owned;  // *f (STN-106)
    if (std::optional<Path> target = pointerTargetPath(e, false)) return target;  // *f
    if (const auto* subscript = dyn_cast<ArraySubscriptExpr>(e)) {
      if (const Expr* base = ownedArrayBase(*subscript)) {
        auto p = pathOf(base);
        if (p) {
          p->open = true;
          p->text = exprText(e, p->text);
        }
        return p;
      }
    }
    // *c.begin(), *c.find(k): avrefererad iterator direkt ur ett std-anrop
    // som bara läser (access): en okänd del av c, som c.front() och v[i].
    if (const Expr* source = dereferencedIteratorSource(e)) {
      std::optional<Path> p = pathOf(cast<CXXMemberCallExpr>(source)->getImplicitObjectArgument());
      if (!p) return std::nullopt;
      p->open = true;
      p->text = "*" + p->text + "." + cast<CXXMemberCallExpr>(source)->getMethodDecl()->getNameAsString() + "(...)";
      return p;
    }
    // v[i], *o, o.value(): en okänd del av behållaren (öppen väg).
    if (const Expr* object = accessorObject(e)) {
      std::optional<Path> p = pathOf(object);
      if (!p) return std::nullopt;
      p->open = true;
      p->text = exprText(e, p->text);
      return p;
    }
    // `it->second`, `(*it).first` on a flat_map iterator: an unknown
    // part of what the iterator points into, as `it->second` on a std::map
    // iterator (or of c, for `c.find(k)->second`).
    if (const auto* m = dyn_cast<MemberExpr>(e))
      if (const CXXOperatorCallExpr* deref = flatMapElementAccess(*m)) {
        const Expr* object = deref->getArg(0);
        if (const Expr* source = dereferencedIteratorSource(deref))
          object = cast<CXXMemberCallExpr>(source)->getImplicitObjectArgument();
        std::optional<Path> p = pathOf(object);
        if (!p) return std::nullopt;
        p->open = true;
        p->text += "->" + m->getMemberDecl()->getNameAsString();
        return p;
      }
    if (const auto* m = dyn_cast<MemberExpr>(e)) {
      const auto* field = dyn_cast<FieldDecl>(m->getMemberDecl());
      if (field == nullptr) return std::nullopt;
      const Expr* base = stripNoOp(m->getBase());
      // o.f där f ligger i en bas: samma objekt, fältet i basen (fältet är
      // en egen FieldDecl, så ett dolt namn är ett annat fält).
      while (const auto* c = dyn_cast<ImplicitCastExpr>(base)) {
        if (c->getCastKind() != CK_UncheckedDerivedToBase && c->getCastKind() != CK_DerivedToBase) break;
        base = stripNoOp(c->getSubExpr());
      }
      std::optional<Path> p;
      if (isa<CXXThisExpr>(base)) {
        p = Path{nullptr, {}, ""};
      } else if (std::optional<Path> owned = m->isArrow() ? owningObjectPath(base, true) : std::nullopt) {
        p = owned;  // f->m för ett ägande fält (STN-106): det f äger
        p->text = p->text.substr(1) + "->";
      } else if (m->isArrow()) {  // o->f: bara genom en accessor (operator->)
        // c.find(k)->f: iteratorn direkt ur ett std-anrop som bara läser;
        // vägen går till c (iteratorns operator-> är annars accessorn, med
        // iteratortemporären som objekt, som ingen väg har).
        const Expr* object = nullptr;
        if (const Expr* source = dereferencedIteratorSource(base))
          object = cast<CXXMemberCallExpr>(source)->getImplicitObjectArgument();
        else
          object = accessorObject(base);
        if (object == nullptr) return std::nullopt;
        p = pathOf(object);
        if (!p) return std::nullopt;
        p->open = true;
        p->text += "->";
      } else {
        p = pathOf(base);
        if (!p) return std::nullopt;
        p->text += ".";
      }
      if (!p->open) p->fields.push_back(field);
      p->text += field->getNameAsString();
      return p;
    }
    return std::nullopt;
  }

  // `p` skrivs: roten noteras (G4, fångster i lambdakroppar). Om ett lån in
  // i p lever avgör lånemodellen (LoanCheck, G2).
  void noteWrite(const Path& p) const {
    if (const auto* vd = dyn_cast_or_null<VarDecl>(p.root)) written_.insert(vd);
    if (effects_ != nullptr && !visibleWrite(p, 0)) effects_->writesHidden = true;
  }
  // En skrivning vars mål inte är en väg: målet är okänt.
  void noteUnknownWrite() const {
    if (effects_ != nullptr) effects_->writesHidden = true;
  }

  // STN-109: syns skrivningen för anroparen som ett argument? Målet är en väg
  // utan referens- och pekarfält, rotad i *this, en parameter eller en lokal
  // (en lokal referens om det den binds till också är det). Annars kan den nå
  // något genom en kontextreferens.
  bool visibleWrite(const Path& p, int depth) const {
    if (depth > 8) return false;
    for (const FieldDecl* f : p.fields)  // ett ägande fält (STN-106) är en del av värdet
      if (f->getType()->isReferenceType() || (f->getType()->isPointerType() && !types_.owning().owning(f)))
        return false;
    if (p.root == nullptr) return true;  // *this
    const auto* vd = dyn_cast<VarDecl>(p.root);
    if (vd == nullptr) return false;
    if (isa<ParmVarDecl>(vd)) return !vd->getType()->isPointerType();
    if (!vd->hasLocalStorage() || vd->getType()->isPointerType()) return false;
    if (!vd->getType()->isReferenceType()) return true;
    const Expr* init = vd->getInit();
    if (init == nullptr) return false;
    std::optional<Path> q = pathOf(init);
    return q && visibleWrite(*q, depth + 1);
  }

 public:
  struct Effects {
    bool writesHidden = false;
    std::map<std::string, std::string> readOnlyCalls;  // usr -> skäl om den skriver dolt
    // see FunctionFacts::cStringParams.
    std::map<unsigned, std::string> cStringParams;
    std::vector<FunctionFacts::OutCall> cStringCalls;
    std::vector<FunctionFacts::CStringForward> cStringForwards;
  };
  void recordEffects(Effects* e) { effects_ = e; }

 private:

  // Returvärdet i en funktion som returnerar `const T&`: en väg rotad i
  // *this eller i en const&-parameter (som överlever anropet), eller `c ? a : b`
  // där båda är det. Anroparen lånar objektet/argumentet (se declStmt).
  Reason refReturnSource(const Expr* e) const {
    if (e == nullptr) return std::string("return without value");
    e = stripNoOp(e);
    if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = stripNoOp(w->getSubExpr());
    if (const auto* c = dyn_cast<ConditionalOperator>(e)) {
      if (auto r = refReturnSource(c->getTrueExpr())) return r;
      return refReturnSource(c->getFalseExpr());
    }
    if (isTemporary(e) || e->isPRValue()) return std::string("returns a reference to a temporary");
    // `return at_index(i);`: en egen const-metod utan referensparametrar
    // pekar in i sitt objekt (bara här; som lokal referens är den ett lån, STN-33).
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e);
        mc != nullptr && mc->getMethodDecl() != nullptr && returnsConstRefIntoThis(*mc->getMethodDecl()))
      e = mc->getImplicitObjectArgument();
    else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e);
             oc != nullptr && oc->getNumArgs() > 0 && oc->getDirectCallee() != nullptr &&
             returnsConstRefIntoThis(*oc->getDirectCallee()))
      e = oc->getArg(0);
    // STN-99: en statisk lokal konstant lever till programmets slut.
    if (const auto* dr = dyn_cast<DeclRefExpr>(stripNoOp(e));
        dr != nullptr && constantStatics_.contains(dyn_cast<VarDecl>(dr->getDecl())))
      return std::nullopt;
    // STN-173: `return data_[i];` i en vytyps S-medlem (front, back,
    // operator[]): en referens till ett element som vyn lånar. Vad den lever
    // längre än avgör lånemodellen.
    if (const auto* sub = dyn_cast<ArraySubscriptExpr>(e); sub != nullptr && ownViewField(sub->getBase()))
      return std::nullopt;
    std::optional<Path> p = pathOf(e);
    if (!p) return std::string("returns a reference that is not a field of *this or a const& parameter");
    // STN-103: genom en lokal iterator (`it->second`, `*it`): vad den pekar in
    // i, och om det lever efter anropet, avgör lånemodellen.
    if (const auto* vd = dyn_cast_or_null<VarDecl>(p->root);
        vd != nullptr && !isa<ParmVarDecl>(vd) && vd->hasLocalStorage() && !vd->getType()->isReferenceType() &&
        types_.isLoanValue(vd->getType()) && !vd->getType()->isPointerType())
      return std::nullopt;
    // STN-158: genom ett lånefält (`h.s` med h ett rent dataaggregat): vad
    // fältet lånar, och om det lever efter anropet, avgör lånemodellen.
    for (const FieldDecl* f : p->fields)
      if (f != nullptr && f->getType()->isLValueReferenceType())
        if (const auto* rd = dyn_cast<CXXRecordDecl>(f->getParent()); rd != nullptr && plainAggregate(*rd))
          return std::nullopt;
    return outlivesCall(*p, "a reference");
  }

  // STN-76: returvärdet i en icke-const metod som ger T&: en väg in i *this,
  // eller `c ? a : b` där båda är det.
  Reason memberRefSource(const Expr* e) const {
    static const std::string kOnly = "a method returning a non-const reference may only return a reference into *this";
    if (e == nullptr) return std::string("return without value");
    e = stripNoOp(e);
    if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = stripNoOp(w->getSubExpr());
    if (const auto* c = dyn_cast<ConditionalOperator>(e)) {
      if (auto r = memberRefSource(c->getTrueExpr())) return r;
      return memberRefSource(c->getFalseExpr());
    }
    if (isTemporary(e) || e->isPRValue()) return std::string("returns a reference to a temporary");
    std::optional<Path> p = pathOf(e);
    if (!p || p->root != nullptr) return kOnly;
    // Genom ett referensfält (Ctx& ctx) är det ett annat objekt: en skrivning
    // genom resultatet syns inte i anroparens väg (G4).
    for (const FieldDecl* f : p->fields)
      if (f->getType()->isReferenceType())
        return "returns a reference through reference member '" + f->getNameAsString() + "'";
    return std::nullopt;
  }

  // Överlever det `p` pekar in i anropet? *this (bara const-metoder, se
  // checkFunction) och const&-parametrar gör det; lokala variabler och
  // värdeparametrar inte.
  static Reason outlivesCall(const Path& p, const std::string& what) {
    if (p.root == nullptr) return std::nullopt;
    const auto* pv = dyn_cast<ParmVarDecl>(p.root);
    const auto* ref = pv != nullptr ? pv->getType()->getAs<LValueReferenceType>() : nullptr;
    if (ref != nullptr && ref->getPointeeType().isConstQualified()) return std::nullopt;
    const auto* nd = dyn_cast<NamedDecl>(p.root);
    std::string into = what == "a reference" ? "a reference to '" : "a pointer into '";
    return "returns " + into + (nd != nullptr ? nd->getNameAsString() : p.text) +
           "', which does not outlive the call";
  }

  // Returvärdet i en funktion som returnerar `const T*`: ett uttryck som
  // klarar de vanliga reglerna. Vad pekaren lånar och att det överlever
  // anropet kontrolleras av lånemodellen (retur av lån av lokala variabler,
  // värdeparametrar och temporärer avvisas).
  Reason pointerReturnSource(const Expr* e) {
    if (e == nullptr) return std::string("return without value");
    return expr(e);
  }

  // Första icke-tomma orsaken, i ordning (till skillnad från all()).
  template <typename... F>
  Reason inOrder(F... fs) {
    Reason out;
    auto step = [&](auto& f) {
      if (out && collect_ == nullptr) return;
      note(out, f());
    };
    (step(fs), ...);
    return out;
  }

  // En init-sats/villkorsvariabel i en if/for/while/switch: lånen den
  // deklarerar lever i hela satsen (stmt() släpper dem vid satsens slut).
  Reason decls(const Stmt* s) { return s == nullptr ? std::nullopt : stmtImpl(s); }

  // Första icke-tomma orsaken. Argumenten utvärderas alla, i ospecificerad
  // ordning: bara för deluttryck som inte deklarerar något.
  template <typename... R>
  static Reason all(R... rs) {
    Reason out;
    ((out = out ? out : rs), ...);
    return out;
  }

  // Tilldelning av en värdetyp som är en ren kopia av värden: trivial, eller
  // implicit/defaulted (medlemsvis kopia av värdetyper).
  static bool isMemberwiseAssign(const CXXOperatorCallExpr* oc) {
    const auto* md = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
    return md != nullptr && (md->isCopyAssignmentOperator() || md->isMoveAssignmentOperator()) &&
           (md->isTrivial() || !md->isUserProvided());
  }

  // Kopierings-/flyttkonstruktor som är en ren kopia av värden.
  static bool isMemberwiseCopy(const CXXConstructorDecl& c) {
    return c.isCopyOrMoveConstructor() && (c.isTrivial() || !c.isUserProvided());
  }

  // Ett uttryck som står som egen sats (eller som for-loopens steg). Bara
  // här får den yttersta noden vara en sidoeffekt (++, --, =, op=, eller ett
  // anrop som ändrar sina argument); operanderna får inte ha egna
  // sidoeffekter. Samma regel som SPARK: inga sidoeffekter inuti uttryck.
  // STN-170: `s << a << b ...;` som hel sats. Strömmen (std::cout, std::cerr,
  // std::clog eller en std::ostream&-parameter) och stegen, vänster till
  // höger: det insatta värdet och, för en egen inserterare, dess funktion.
  struct OutputStep {
    const Expr* inserted;
    const FunctionDecl* userInserter;  // null: std:s operator<<
  };
  struct OutputChain {
    std::string stream;
    std::vector<OutputStep> steps;
    const Expr* root = nullptr;  // strömmen längst till vänster
  };

  static std::optional<OutputChain> outputChain(const Expr* e) {
    std::vector<OutputStep> steps;
    for (;;) {
      e = e->IgnoreParenImpCasts();
      const CXXOperatorCallExpr* oc = insertionStep(e);
      if (oc == nullptr) break;
      const FunctionDecl* fd = oc->getDirectCallee();
      steps.push_back({oc->getArg(1), inSystemHeader(*fd) ? nullptr : fd});
      e = oc->getArg(0);
    }
    if (steps.empty()) return std::nullopt;
    std::string name = standardStream(e);
    if (name.empty()) name = streamParameter(e);
    if (name.empty()) name = localStream(e);  // STN-170 del 1
    if (name.empty()) return std::nullopt;
    std::reverse(steps.begin(), steps.end());
    return OutputChain{name, steps, e};
  }

  // En manipulator utan argument (`std::endl`, `std::hex`): en funktion i std.
  static bool manipulator(const Expr* e) {
    const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
    const auto* fd = dr != nullptr ? dyn_cast<FunctionDecl>(dr->getDecl()) : nullptr;
    if (fd == nullptr || !inSystemHeader(*fd)) return false;
    // [basefield.manip], [adjustfield.manip], [floatfield.manip],
    // [fmtflags.manip]: each sets or clears format flags of the stream and
    // returns it, like std::hex.
    static const std::set<std::string> names = {
        "std::endl",      "std::flush",       "std::ends",        "std::hex",          "std::dec",
        "std::oct",       "std::boolalpha",   "std::noboolalpha", "std::fixed",        "std::scientific",
        "std::hexfloat",  "std::defaultfloat", "std::left",       "std::right",        "std::internal",
        "std::showbase",  "std::noshowbase",  "std::showpoint",   "std::noshowpoint",  "std::showpos",
        "std::noshowpos", "std::uppercase",   "std::nouppercase", "std::unitbuf",      "std::nounitbuf"};
    return names.contains(fd->getQualifiedNameAsString());
  }

  // `std::setw(n)`, `std::setfill(c)`, `std::setprecision(n)`: argumentet läses.
  static const CallExpr* manipulatorCall(const Expr* e) {
    const auto* call = dyn_cast<CallExpr>(e->IgnoreImplicit());
    const FunctionDecl* fd = call != nullptr ? call->getDirectCallee() : nullptr;
    if (fd == nullptr || !inSystemHeader(*fd) || call->getNumArgs() != 1) return nullptr;
    std::string n = fd->getQualifiedNameAsString();
    return n == "std::setw" || n == "std::setfill" || n == "std::setprecision" || n == "std::setbase" ||
                   n == "std::setiosflags" || n == "std::resetiosflags"
               ? call
               : nullptr;
  }

  // [quoted.manip]: `out << std::quoted(s)` writes s between delimiters,
  // escaping delimiters and escape characters in it. The object returned holds
  // a reference to s (or the pointer of a literal) and is used up by the
  // insertion: s is read, as when inserted itself. s shall be insertable as a
  // string; the delimiter and the escape are characters, read.
  static const CallExpr* quotedCall(const Expr* e) {
    const auto* call = dyn_cast<CallExpr>(e->IgnoreImplicit());
    const FunctionDecl* fd = call != nullptr ? call->getDirectCallee() : nullptr;
    if (fd == nullptr || !inSystemHeader(*fd) || call->getNumArgs() < 1 || call->getNumArgs() > 3) return nullptr;
    if (fd->getQualifiedNameAsString() != "std::quoted") return nullptr;
    const Expr* text = call->getArg(0);
    if (text->getType()->isCharType() || !insertable(text)) return nullptr;
    return call;
  }

  // Ett insatt värde som strömmen skriver med sin egen kod (STN-170).
  // STN-170: an ordinary string literal, or a `?:` whose branches are each
  // one (recursively, through parentheses): `b ? " (home)" : " (away)"`.
  // Every branch is static, terminated text, like the literal itself.
  static bool literalChoice(const Expr* arg) {
    const Expr* a = arg->IgnoreParenImpCasts();
    if (const auto* lit = dyn_cast<StringLiteral>(a)) return lit->isOrdinary();
    if (const auto* c = dyn_cast<ConditionalOperator>(a))
      return literalChoice(c->getTrueExpr()) && literalChoice(c->getFalseExpr());
    return false;
  }

  // The conditions of a literalChoice run code: each is checked as an
  // expression of its own, the branches are constant text.
  Reason choiceConditions(const Expr* arg) {
    const auto* c = dyn_cast<ConditionalOperator>(arg->IgnoreParenImpCasts());
    if (c == nullptr) return std::nullopt;
    markRead(c->getCond());
    if (auto r = expr(c->getCond())) return r;
    if (auto r = choiceConditions(c->getTrueExpr())) return r;
    return choiceConditions(c->getFalseExpr());
  }

  // `typeid(x)` whose only use is as the object of name() or hash_code()
  // (through implicit conversions and parentheses).
  bool typeInfoQuery(const CXXTypeidExpr& ti) const {
    ParentMapContext& pm = const_cast<ASTContext&>(types_.context()).getParentMapContext();
    const Stmt* at = &ti;
    for (;;) {
      DynTypedNodeList ps = pm.getParents(*at);
      if (ps.size() != 1) return false;
      const Stmt* up = ps[0].get<Stmt>();
      if (up == nullptr) return false;
      if (isa<ParenExpr, ImplicitCastExpr, MaterializeTemporaryExpr>(up)) {
        at = up;
        continue;
      }
      if (const auto* m = dyn_cast<MemberExpr>(up)) {
        const auto* md = dyn_cast<CXXMethodDecl>(m->getMemberDecl());
        return md != nullptr && md->isConst() && systemStdClass(md->getParent(), "std::type_info") &&
               (md->getName() == "name" || md->getName() == "hash_code");
      }
      return false;
    }
  }

  // `"text"` as a `const char*` (the decay of an ordinary string
  // literal of char, through parentheses).
  static bool literalDecay(const CastExpr& c) {
    if (c.getCastKind() != CK_ArrayToPointerDecay) return false;
    const auto* lit = dyn_cast<StringLiteral>(c.getSubExpr()->IgnoreParens());
    if (lit == nullptr || !lit->isOrdinary()) return false;
    QualType to = c.getType();
    return to->isPointerType() && to->getPointeeType().isConstQualified();
  }

  // the decay of a literal choice as a whole, to a pointer to const.
  static bool literalChoiceDecay(const CastExpr& c) {
    if (c.getCastKind() != CK_ArrayToPointerDecay) return false;
    const Expr* sub = c.getSubExpr()->IgnoreParens();
    if (!isa<ConditionalOperator>(sub) || !literalChoice(sub)) return false;
    QualType to = c.getType();
    return to->isPointerType() && to->getPointeeType().isConstQualified();
  }

  static bool charPointer(QualType t) {
    t = t.getNonReferenceType().getCanonicalType();
    if (const auto* a = t->getAsArrayTypeUnsafe()) return a->getElementType()->isSpecificBuiltinType(BuiltinType::Char_S);
    return t->isPointerType() && t->getPointeeType()->isSpecificBuiltinType(BuiltinType::Char_S);
  }

  static bool systemStdClass(const CXXRecordDecl* rd, const char* name) {
    if (rd == nullptr || !rd->getASTContext().getSourceManager().isInSystemHeader(rd->getLocation())) return false;
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
      return spec->getSpecializedTemplate()->getQualifiedNameAsString() == name;
    return rd->getQualifiedNameAsString() == name;
  }

  static bool constCharPointer(QualType t) {
    t = t.getCanonicalType();
    if (!t->isPointerType()) return false;
    QualType pointee = t->getPointeeType();
    return pointee.isConstQualified() && !pointee.isVolatileQualified() &&
           pointee->isSpecificBuiltinType(BuiltinType::Char_S);
  }

  // a `const char*` value parameter of the function being checked
  // that is only read (never assigned, its address never taken, no lambda
  // captures it by reference), when every call of the function is one that
  // Stone sees: not a lambda, not a virtual function (a call through the
  // base would not check the argument), not main. Its callers must give a
  // C string (FunctionFacts::cStringParams, Classify).
  const ParmVarDecl* cStringParam(const DeclRefExpr* dr) const {
    const auto* p = dyn_cast<ParmVarDecl>(dr->getDecl());
    if (p == nullptr || effects_ == nullptr || moveFunction_ == nullptr || !moveFunction_->hasBody() ||
        dr->refersToEnclosingVariableOrCapture() || p->getDeclContext() != moveFunction_ ||
        !(constCharPointer(p->getType()) || constCharArrayRef(p->getType())) || moveFunction_->isMain() ||
        moveFunction_->isVariadic())
      return nullptr;
    bool arrayRef = constCharArrayRef(p->getType());
    if (const auto* md = dyn_cast<CXXMethodDecl>(moveFunction_); md != nullptr && (md->isVirtual() || md->getParent()->isLambda()))
      return nullptr;
    ParentMapContext& pm = p->getASTContext().getParentMapContext();
    bool ok = true;
    std::function<void(const Stmt*)> scan = [&](const Stmt* s) {
      if (s == nullptr || !ok) return;
      if (const auto* lam = dyn_cast<LambdaExpr>(s))
        for (const LambdaCapture& cap : lam->captures())
          if (cap.capturesVariable() && cap.getCapturedVar() == p && cap.getCaptureKind() == LCK_ByRef) ok = false;
      if (const auto* ref = dyn_cast<DeclRefExpr>(s); ref != nullptr && ref->getDecl() == p) {
        DynTypedNodeList ps = pm.getParents(*ref);
        const Expr* up = ps.empty() ? nullptr : ps[0].get<Expr>();
        while (const auto* paren = dyn_cast_or_null<ParenExpr>(up)) {
          DynTypedNodeList pp = pm.getParents(*paren);
          up = pp.empty() ? nullptr : pp[0].get<Expr>();
        }
        const auto* ic = dyn_cast_or_null<ImplicitCastExpr>(up);
        // a `const char (&)[N]` is only read through its decay to a
        // `const char*` (the array elements are const).
        CastKind read = arrayRef ? CK_ArrayToPointerDecay : CK_LValueToRValue;
        // Handed on to a `const char (&)[N]` parameter: a forward
        // (cStringArgument), the callee's need becomes this function's.
        bool forward = false;
        if (const auto* call = dyn_cast_or_null<CallExpr>(up); arrayRef && call != nullptr)
          if (const FunctionDecl* callee = call->getDirectCallee())
            for (unsigned k = 0; k < call->getNumArgs() && k < callee->getNumParams(); ++k)
              if (call->getArg(k)->IgnoreParens() == ref && constCharArrayRef(callee->getParamDecl(k)->getType()))
                forward = true;
        if (!forward && (ic == nullptr || ic->getCastKind() != read)) ok = false;  // p = ..., &p, ++p, T& r = p
      }
      for (const Stmt* k : s->children()) scan(k);
    };
    scan(moveFunction_->getBody());
    if (const auto* ctor = dyn_cast<CXXConstructorDecl>(moveFunction_))
      for (const CXXCtorInitializer* init : ctor->inits()) scan(init->getInit());
    return ok ? p : nullptr;
  }

  // `const char (&)[N]`, as a template parameter `const T&` with T =
  // char[N] (`out("text")`).
  static bool constCharArrayRef(QualType t) {
    if (!t->isLValueReferenceType()) return false;
    QualType a = t->getPointeeType();
    const auto* arr = a->getAsArrayTypeUnsafe();
    if (arr == nullptr || !isa<ConstantArrayType>(arr)) return false;
    QualType el = a.getCanonicalType()->getAsArrayTypeUnsafe()->getElementType();
    return (a.isConstQualified() || el.isConstQualified()) && !el.isVolatileQualified() &&
           el->isSpecificBuiltinType(BuiltinType::Char_S);
  }

  // a char array initialised from an ordinary string literal whose
  // terminator stays: a const array, or a local one whose elements are only
  // written at constant indices before the literal's NUL, read by index, or
  // read through its decay to a `const char*`. Not captured by reference.
  bool literalArray(const VarDecl& v) const {
    // ASTContext's form carries the array's const on the element type.
    const ConstantArrayType* arr = v.getASTContext().getAsConstantArrayType(v.getType());
    if (arr == nullptr || !arr->getElementType()->isSpecificBuiltinType(BuiltinType::Char_S)) return false;
    const Expr* init = v.getInit();
    if (init == nullptr) return false;
    const auto* lit = dyn_cast<StringLiteral>(init->IgnoreParenImpCasts());
    if (lit == nullptr || !lit->isOrdinary()) return false;
    if (arr->getElementType().isConstQualified()) return true;
    if (!v.hasLocalStorage() || moveFunction_ == nullptr || !moveFunction_->hasBody()) return false;
    uint64_t terminator = lit->getLength();
    ParentMapContext& pm = v.getASTContext().getParentMapContext();
    auto parentOf = [&](const Expr* e) {
      for (;;) {
        DynTypedNodeList ps = pm.getParents(*e);
        const Expr* up = ps.empty() ? nullptr : ps[0].get<Expr>();
        if (const auto* paren = dyn_cast_or_null<ParenExpr>(up)) { e = paren; continue; }
        return up;
      }
    };
    bool ok = true;
    std::function<void(const Stmt*)> scan = [&](const Stmt* s) {
      if (s == nullptr || !ok) return;
      if (const auto* lam = dyn_cast<LambdaExpr>(s))
        for (const LambdaCapture& cap : lam->captures())
          if (cap.capturesVariable() && cap.getCapturedVar() == &v && cap.getCaptureKind() == LCK_ByRef) ok = false;
      if (const auto* ref = dyn_cast<DeclRefExpr>(s); ref != nullptr && ref->getDecl() == &v) {
        const auto* decay = dyn_cast_or_null<ImplicitCastExpr>(parentOf(ref));
        if (decay == nullptr || decay->getCastKind() != CK_ArrayToPointerDecay) {
          ok = false;  // &s, a reference to s, sizeof is unevaluated but harmless: kept strict
        } else if (const auto* sub = dyn_cast_or_null<ArraySubscriptExpr>(parentOf(decay)); sub != nullptr && sub->getBase()->IgnoreParenImpCasts() == ref) {
          Expr::EvalResult idx;
          bool constant = sub->getIdx()->EvaluateAsInt(idx, v.getASTContext());
          const auto* read = dyn_cast_or_null<ImplicitCastExpr>(parentOf(sub));
          bool isRead = read != nullptr && read->getCastKind() == CK_LValueToRValue;
          if (!isRead && !(constant && idx.Val.getInt().isNonNegative() && idx.Val.getInt().getZExtValue() < terminator))
            ok = false;
        } else {
          const auto* toConst = dyn_cast_or_null<ImplicitCastExpr>(parentOf(decay));
          bool constView = toConst != nullptr && toConst->getCastKind() == CK_NoOp && constCharPointer(toConst->getType());
          if (!constView && !constCharPointer(decay->getType())) ok = false;  // a `char*`: may write
        }
      }
      for (const Stmt* k : s->children()) scan(k);
    };
    scan(moveFunction_->getBody());
    return ok;
  }

  // STN-170, the caller's side: an argument for a `const char*` parameter of
  // the program's own. A parameter of this function handed on is a forward
  // (the callee's need becomes this function's); a known C string needs
  // nothing; anything else is rejected if the callee needs a C string there.
  void cStringArgument(const FunctionDecl& callee, unsigned i, const Expr* argument) {
    if (effects_ == nullptr || i >= callee.getNumParams() || inSystemHeader(callee) ||
        !(constCharPointer(callee.getParamDecl(i)->getType()) || constCharArrayRef(callee.getParamDecl(i)->getType())))
      return;
    if (const auto* d = dyn_cast<CXXDefaultArgExpr>(argument)) argument = d->getExpr();
    std::string usr = usrOf(callee);
    if (const auto* dr = dyn_cast<DeclRefExpr>(argument->IgnoreParenImpCasts()))
      if (const ParmVarDecl* p = cStringParam(dr)) {
        effects_->cStringForwards.push_back({usr, i, p->getFunctionScopeIndex(), p->getNameAsString()});
        return;
      }
    // A known source needs nothing. (A parameter of this function inside a
    // `?:` becomes a need of this function: stricter, never weaker.)
    if (cStringSource(argument)) return;
    effects_->cStringCalls.push_back(
        {usr, i, "argument " + std::to_string(i + 1) + " of the call to '" + displayName(callee) + "'"});
  }

  // a C string whose text is terminated and alive where it is used:
  // - an ordinary string literal, or a `?:` of such sources;
  // - `s.c_str()` or `s.data()` of a std::string (the loan model follows s);
  // - `e.what()` of std::exception or a std class derived from it, and
  //   `typeid(x).name()` (text owned by the library);
  // - a local `const char*` whose initializer and every assignment is such a
  //   source, whose address is never taken and that no lambda captures;
  // - a call of a function of the program's own with a definition, whose
  //   every return value is such a source (checked as a callee as usual).
  // Not a parameter, not a char array of the program's own (its terminator
  // is not known), not std::string_view::data().
  bool cStringSource(const Expr* e, int depth = 0) const {
    if (e == nullptr || depth > 8 || !charPointer(e->getType())) return false;
    const Expr* a = e->IgnoreParenImpCasts();
    if (const auto* lit = dyn_cast<StringLiteral>(a)) return lit->isOrdinary();
    if (const auto* c = dyn_cast<ConditionalOperator>(a))
      return cStringSource(c->getTrueExpr(), depth + 1) && cStringSource(c->getFalseExpr(), depth + 1);
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(a)) {
      const CXXMethodDecl* md = mc->getMethodDecl();
      if (md == nullptr) return false;
      std::string n = md->getNameAsString();
      const CXXRecordDecl* rd = md->getParent();
      if ((n == "c_str" || n == "data") && systemStdClass(rd, "std::basic_string")) return true;
      if (n == "name" && systemStdClass(rd, "std::type_info")) return true;
      if (n == "what" && rd != nullptr && rd->getASTContext().getSourceManager().isInSystemHeader(md->getLocation()) &&
          rd->getQualifiedNameAsString().rfind("std::", 0) == 0)
        return true;
      return false;
    }
    if (const auto* call = dyn_cast<CallExpr>(a)) {
      const FunctionDecl* fd = call->getDirectCallee();
      const FunctionDecl* def = nullptr;
      if (fd == nullptr || (isa<CXXMethodDecl>(fd) && cast<CXXMethodDecl>(fd)->isVirtual()) || !fd->hasBody(def) ||
          def->getASTContext().getSourceManager().isInSystemHeader(def->getLocation()))
        return false;
      if (!cStringFunctions_.contains(def)) {
        if (cStringPending_.contains(def)) return true;  // recursion: the other returns decide
        cStringPending_.insert(def);
        bool ok = true;
        bool any = false;
        std::function<void(const Stmt*)> scan = [&](const Stmt* s) {
          if (s == nullptr || !ok || isa<LambdaExpr>(s)) return;
          if (const auto* r = dyn_cast<ReturnStmt>(s)) {
            any = true;
            ok = r->getRetValue() != nullptr && cStringSource(r->getRetValue(), depth + 1);
            return;
          }
          for (const Stmt* k : s->children()) scan(k);
        };
        scan(def->getBody());
        cStringPending_.erase(def);
        if (!ok || !any) return false;
        cStringFunctions_.insert(def);
      }
      return true;
    }
    if (const auto* dr = dyn_cast<DeclRefExpr>(a)) {
      // A `const char*` parameter that every caller must give a C string
      // (FunctionFacts::cStringParams; the requirement is shown).
      if (const ParmVarDecl* p = cStringParam(dr)) {
        effects_->cStringParams.emplace(p->getFunctionScopeIndex(), p->getNameAsString());
        return true;
      }
      const auto* v = dyn_cast<VarDecl>(dr->getDecl());
      if (v != nullptr && !isa<ParmVarDecl>(v) && v->getType()->isArrayType() && !dr->refersToEnclosingVariableOrCapture())
        return literalArray(*v);
      if (v == nullptr || !v->hasLocalStorage() || isa<ParmVarDecl>(v) || v->getType()->isReferenceType() ||
          !v->getType()->isPointerType() || dr->refersToEnclosingVariableOrCapture())
        return false;
      if (v->getInit() == nullptr || !cStringSource(v->getInit(), depth + 1)) return false;
      if (moveFunction_ == nullptr || !moveFunction_->hasBody()) return false;
      ParentMapContext& pm = v->getASTContext().getParentMapContext();
      bool ok = true;
      std::function<void(const Stmt*)> scan = [&](const Stmt* s) {
        if (s == nullptr || !ok) return;
        if (const auto* lam = dyn_cast<LambdaExpr>(s)) {
          for (const LambdaCapture& cap : lam->captures())
            if (cap.capturesVariable() && cap.getCapturedVar() == v && cap.getCaptureKind() == LCK_ByRef) ok = false;
        }
        if (const auto* ref = dyn_cast<DeclRefExpr>(s); ref != nullptr && ref->getDecl() == v) {
          DynTypedNodeList ps = pm.getParents(*ref);
          const Expr* up = ps.empty() ? nullptr : ps[0].get<Expr>();
          while (const auto* paren = dyn_cast_or_null<ParenExpr>(up)) {
            DynTypedNodeList pp = pm.getParents(*paren);
            up = pp.empty() ? nullptr : pp[0].get<Expr>();
          }
          if (const auto* ic = dyn_cast_or_null<ImplicitCastExpr>(up); ic != nullptr && ic->getCastKind() == CK_LValueToRValue) {
            // read
          } else if (const auto* b = dyn_cast_or_null<BinaryOperator>(up);
                     b != nullptr && b->getOpcode() == BO_Assign && b->getLHS()->IgnoreParens() == ref) {
            if (!cStringSource(b->getRHS(), depth + 1)) ok = false;
          } else {
            ok = false;  // &p, a reference to p, ++p, p += n ...
          }
        }
        for (const Stmt* k : s->children()) scan(k);
      };
      scan(moveFunction_->getBody());
      return ok;
    }
    return false;
  }

  // [time.clock.system.nonmembers], [time.clock.local]: a sys_time (or a
  // local_time, written as the sys_time) with an integer count is written as
  // std::format("{:L%F %T}", tp), and a sys_days as its year_month_day; only
  // integer fields, no code of the program's own runs. Other clocks
  // (utc_clock needs the leap-second database) stay out. `precondition`:
  // the count is signed and 64 bits or more, and not in days, so the start
  // of its day (floor<days>, converted back to the count) may not fit: near
  // the count's minimum it overflows in the library.
  static bool outputTimePoint(const clang::ClassTemplateSpecializationDecl& spec, bool& precondition) {
    using namespace clang;
    if (spec.getTemplateArgs().size() != 2) return false;
    const TemplateArgument& clock = spec.getTemplateArgs()[0];
    const TemplateArgument& dur = spec.getTemplateArgs()[1];
    if (clock.getKind() != TemplateArgument::Type || dur.getKind() != TemplateArgument::Type) return false;
    const CXXRecordDecl* c = clock.getAsType()->getAsCXXRecordDecl();
    std::string cn = c != nullptr ? c->getQualifiedNameAsString() : "";
    if (cn != "std::chrono::system_clock" && cn != "std::chrono::_V2::system_clock" && cn != "std::chrono::local_t")
      return false;
    const auto* d = dyn_cast_or_null<ClassTemplateSpecializationDecl>(dur.getAsType()->getAsCXXRecordDecl());
    if (d == nullptr || d->getSpecializedTemplate()->getQualifiedNameAsString() != "std::chrono::duration" ||
        d->getTemplateArgs().size() != 2 || d->getTemplateArgs()[0].getKind() != TemplateArgument::Type ||
        d->getTemplateArgs()[1].getKind() != TemplateArgument::Type)
      return false;
    QualType rep = d->getTemplateArgs()[0].getAsType().getCanonicalType();
    if (!rep->isIntegerType() || rep->isEnumeralType() || rep->isBooleanType()) return false;
    bool days = false;
    if (const auto* r = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
            d->getTemplateArgs()[1].getAsType()->getAsCXXRecordDecl());
        r != nullptr && r->getTemplateArgs().size() == 2 &&
        r->getTemplateArgs()[0].getKind() == TemplateArgument::Integral &&
        r->getTemplateArgs()[1].getKind() == TemplateArgument::Integral)
      days = r->getTemplateArgs()[0].getAsIntegral() == 86400 && r->getTemplateArgs()[1].getAsIntegral() == 1;
    precondition = !days && rep->isSignedIntegerType() && spec.getASTContext().getTypeSize(rep) >= 64;
    return true;
  }

  // libstdc++'s std::flat_map iterator (std::_Flat_map_impl<...>::_Iterator).
  static bool isFlatMapIterator(const CXXRecordDecl* rd) {
    const auto* outer = dyn_cast<CXXRecordDecl>(rd->getDeclContext());
    return rd->getName() == "_Iterator" && outer != nullptr && outer->getName() == "_Flat_map_impl" &&
           outer->isInStdNamespace() &&
           rd->getASTContext().getSourceManager().isInSystemHeader(rd->getLocation());
  }

  // in `it->second` or `(*it).first` on a std::flat_map iterator,
  // the call of the iterator's operator* or operator-> (through the proxy
  // that operator-> gives); otherwise nullptr.
  static const CXXOperatorCallExpr* flatMapElementAccess(const MemberExpr& m) {
    const auto* field = dyn_cast<FieldDecl>(m.getMemberDecl());
    if (field == nullptr || (field->getName() != "first" && field->getName() != "second")) return nullptr;
    auto strip = [](const Expr* e) {
      for (;;) {
        e = e->IgnoreParens();
        if (const auto* ic = dyn_cast<ImplicitCastExpr>(e); ic != nullptr && ic->getCastKind() == CK_NoOp)
          e = ic->getSubExpr();
        else if (const auto* mt = dyn_cast<MaterializeTemporaryExpr>(e))
          e = mt->getSubExpr();
        else
          return e;
      }
    };
    auto onIterator = [](const Expr* e, OverloadedOperatorKind op) -> const CXXOperatorCallExpr* {
      const auto* oc = dyn_cast<CXXOperatorCallExpr>(e);
      if (oc == nullptr || oc->getOperator() != op || oc->getNumArgs() != 1) return nullptr;
      const auto* md = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
      if (md == nullptr || !inSystemHeader(*md)) return nullptr;
      const CXXRecordDecl* rd = oc->getArg(0)->getType().getNonReferenceType()->getAsCXXRecordDecl();
      return rd != nullptr && isFlatMapIterator(rd) ? oc : nullptr;
    };
    const Expr* base = strip(m.getBase());
    if (!m.isArrow()) return onIterator(base, OO_Star);
    // it->second: proxy.operator->() on the proxy from it.operator->().
    const auto* proxy = dyn_cast<CXXOperatorCallExpr>(base);
    if (proxy == nullptr || proxy->getOperator() != OO_Arrow || proxy->getNumArgs() != 1) return nullptr;
    const auto* pmd = dyn_cast_or_null<CXXMethodDecl>(proxy->getDirectCallee());
    if (pmd == nullptr || !inSystemHeader(*pmd) || pmd->getParent()->getName() != "pointer") return nullptr;
    return onIterator(strip(proxy->getArg(0)), OO_Arrow);
  }

  // `wide`: the stream is std::wcout, std::wcerr or std::wclog; it
  // also takes wide literals and std::wstring/std::wstring_view, and widens
  // ordinary text ([ostream.inserters.character]).
  static bool insertable(const Expr* arg, bool wide = false) {
    if (literalChoice(arg)) return true;
    const Expr* a = arg->IgnoreParenImpCasts();
    if (const auto* lit = dyn_cast<StringLiteral>(a)) return lit->isOrdinary() || (wide && lit->isWide());
    if (const auto* ch = dyn_cast<CharacterLiteral>(a))
      return ch->getKind() == CharacterLiteralKind::Ascii || (wide && ch->getKind() == CharacterLiteralKind::Wide);
    QualType t = arg->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType();
    if (t->isBooleanType() || t->isIntegerType()) return !t->isEnumeralType();
    if (t->isRealFloatingType()) return true;
    // STN-174, [fs.path.io]: a std::filesystem::path is written as
    // std::quoted(p.string()).
    if (const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
        rd != nullptr && rd->getASTContext().getSourceManager().isInSystemHeader(rd->getLocation())) {
      std::string n = rd->getQualifiedNameAsString();
      if (n == "std::filesystem::path" || n == "std::filesystem::__cxx11::path") return true;
      // [time.cal.day.nonmembers] ... [time.cal.ymwdlast.nonmembers]:
      // a calendar value is written through std::format with a fixed
      // specification ("{:%F}" and the like), and an invalid value adds
      // " is not a valid ..."; only integer fields, no code of the program's
      // own runs.
      static const std::set<std::string> calendar = {
          "std::chrono::day",           "std::chrono::month",          "std::chrono::year",
          "std::chrono::weekday",       "std::chrono::weekday_indexed", "std::chrono::weekday_last",
          "std::chrono::month_day",     "std::chrono::month_day_last", "std::chrono::month_weekday",
          "std::chrono::month_weekday_last", "std::chrono::year_month", "std::chrono::year_month_day",
          "std::chrono::year_month_day_last", "std::chrono::year_month_weekday",
          "std::chrono::year_month_weekday_last"};
      if (calendar.contains(n)) return true;
    }
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
    if (spec == nullptr || spec->getTemplateArgs().size() == 0) return false;
    std::string name = spec->getSpecializedTemplate()->getQualifiedNameAsString();
    bool system = spec->getASTContext().getSourceManager().isInSystemHeader(spec->getLocation());
    // [bitset.operators]: the bits as characters '0' and '1'.
    if (name == "std::bitset" && system) return true;
    // [complex.ops]: "(re,im)" with the stream's flags; only for float,
    // double and long double, so no code of the program's own runs.
    if (name == "std::complex" && system) {
      const TemplateArgument& v = spec->getTemplateArgs()[0];
      return v.getKind() == TemplateArgument::Type && v.getAsType()->isRealFloatingType();
    }
    // [time.duration.io]: the count, then the unit suffix; only for an
    // arithmetic count, so no code of the program's own runs.
    if (name == "std::chrono::duration" && system) {
      const TemplateArgument& v = spec->getTemplateArgs()[0];
      return v.getKind() == TemplateArgument::Type && v.getAsType()->isArithmeticType() &&
             !v.getAsType()->isEnumeralType();
    }
    if (name == "std::chrono::time_point" && system) {
      bool unused = false;
      return outputTimePoint(*spec, unused);
    }
    if (name != "std::basic_string" && name != "std::basic_string_view") return false;
    const TemplateArgument& ch = spec->getTemplateArgs()[0];
    if (ch.getKind() != TemplateArgument::Type) return false;
    if (wide) return ch.getAsType()->isWideCharType();
    return ch.getAsType()->isSpecificBuiltinType(BuiltinType::Char_S);
  }

  // STN-170: en egen inserterare returnerar sin första parameter, själv eller
  // som vänstra led i en kedja (`return out << a.value << " år";`).
  Reason streamReturnSource(const Expr* e) {
    const auto* dr = e != nullptr ? dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts()) : nullptr;
    if (dr != nullptr && dr->getDecl() == streamReturn_) return std::nullopt;
    const Expr* inner = e != nullptr ? e->IgnoreParens() : nullptr;
    if (const auto* w = dyn_cast_or_null<ExprWithCleanups>(inner)) inner = w->getSubExpr();
    auto chain = inner != nullptr ? outputChain(inner) : std::nullopt;
    const Expr* root = inner;
    while (root != nullptr) {
      const CXXOperatorCallExpr* oc = insertionStep(root->IgnoreParenImpCasts());
      if (oc == nullptr) break;
      root = oc->getArg(0);
    }
    const auto* rootRef = root != nullptr ? dyn_cast<DeclRefExpr>(root->IgnoreParenImpCasts()) : nullptr;
    if (!chain || rootRef == nullptr || rootRef->getDecl() != streamReturn_)
      return std::string("an inserter may only return its stream parameter (STN-170)");
    return outputStatement(*chain);
  }

  // STN-170 del 1: deklarationen av en lokal utström. std::ofstream: utan
  // argument, eller en sökväg (std::string, en literal) och
  // möjligen ett öppningsläge (en konstant); std::ostringstream: utan argument
  // eller ett läge. Aldrig en kopia eller flytt (strömmar kopieras inte,
  // och en flytt skulle ge två namn på en buffert).
  Reason streamLocal(const VarDecl& vd, const std::string& kind) {
    std::string head = "local variable '" + localName(vd) + "' of type " + kind;
    const auto* ce = vd.getInit() != nullptr ? dyn_cast<CXXConstructExpr>(vd.getInit()->IgnoreImplicit()) : nullptr;
    if (ce != nullptr && ce->getConstructor()->isCopyOrMoveConstructor())
      return head + " is moved from another stream (STN-170: a stream is never moved or copied)";
    if (ce == nullptr || !inSystemHeader(*ce->getConstructor()))
      return head + " is not constructed by std (STN-170)";
    if (vd.getType().isConstQualified() || vd.getType().isVolatileQualified())
      return head + " shall not be const or volatile (STN-170)";
    const ASTContext& ctx = vd.getASTContext();
    unsigned n = ce->getNumArgs();
    unsigned first = 0;
    bool file = kind == "std::ofstream" || kind == "std::ifstream" || kind == "std::fstream";
    std::string rule = kind == "std::ofstream" || kind == "std::ostringstream" ? "STN-170" : "STN-171";
    if ((file || kind == "std::istringstream" || kind == "std::stringstream") && n >= 1 && !isa<CXXDefaultArgExpr>(ce->getArg(0)) &&
        !ce->getArg(0)->getType()->isEnumeralType() && !ce->getArg(0)->getType()->isIntegerType()) {
      const Expr* arg = ce->getArg(0);
      QualType t = arg->getType().getNonReferenceType().getUnqualifiedType();
      // [ofstream.cons], [ifstream.cons]: sökvägen läses som en NUL-avslutad
      // sträng; en godtycklig const char* kan sakna NUL, en std::string och en
      // literal inte. [istringstream.cons]: texten kopieras ur en std::string
      // (eller en std::string_view, som har sin längd).
      bool literal = isa<StringLiteral>(arg->IgnoreParenImpCasts());
      const auto* str = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
      std::string tn = str != nullptr ? str->getSpecializedTemplate()->getQualifiedNameAsString() : "";
      bool ok = tn == "std::basic_string" || (!file && tn == "std::basic_string_view");
      // STN-170: också en std::filesystem::path (STN-174). Konstruktorn läser
      // s.c_str() och sparar inget ([ifstream.cons]), som för en std::string.
      if (const CXXRecordDecl* rd = t->getAsCXXRecordDecl(); file && rd != nullptr) {
        std::string qn = rd->getQualifiedNameAsString();
        ok = ok || ((qn == "std::filesystem::path" || qn == "std::filesystem::__cxx11::path") &&
                    ctx.getSourceManager().isInSystemHeader(rd->getLocation()));
      }
      if (!literal && !ok)
        return head + (file ? " is opened with a path of type " : " is constructed from a value of type ") +
               t.getAsString() + " (" + rule +
               (file ? ": a std::string, a std::filesystem::path or a literal)"
                     : ": a std::string, a std::string_view or a literal)");
      if (!literal) {
        markRead(arg);
        if (auto r = expr(arg)) return r;
      }
      first = 1;
    }
    for (unsigned i = first; i < n; ++i) {
      const Expr* a = ce->getArg(i);
      if (isa<CXXDefaultArgExpr>(a)) continue;
      if (!a->isCXX11ConstantExpr(ctx)) return head + " is opened with a mode that is not a constant (" + rule + ")";
    }
    // En fil är ut- eller indata utanför programmet; en sträng bara en std-typ.
    if (kind == "std::ofstream") callees_.emplace("output:" + kind, Callee{kind, "output " + kind, true, ""});
    else if (kind == "std::ifstream") callees_.emplace("input:" + kind, Callee{kind, "input " + kind, true, ""});
    else if (kind == "std::fstream") {
      callees_.emplace("input:" + kind, Callee{kind, "input " + kind, true, ""});
      callees_.emplace("output:" + kind, Callee{kind, "output " + kind, true, ""});
    }
    else callees_.emplace("type:" + kind, Callee{kind, kind == "std::ostringstream"  ? "type std::basic_ostringstream"
                                                       : kind == "std::stringstream" ? "type std::basic_stringstream"
                                                                                      : "type std::basic_istringstream",
                                                 true, ""});
    return std::nullopt;
  }

  // STN-170 del 1: medlemmar som godtas på en lokal utström. Frågorna
  // läser strömmen; close och flush ändrar den (bara som egen sats).
  static std::optional<bool> streamMember(const CXXMethodDecl& md, const std::string& kind) {
    if (isa<CXXConversionDecl>(md)) return false;  // `if (f)`
    std::string n = md.getNameAsString();
    if (n == "good" || n == "fail" || n == "bad" || n == "eof" || n == "operator!") return false;
    bool file = kind == "std::ofstream" || kind == "std::ifstream" || kind == "std::fstream";
    if (file && n == "is_open") return false;
    // STN-171 del 3: sökning och läge i en ström åt båda hållen (riktningen
    // följs av streamDirections).
    bool both = kind == "std::fstream" || kind == "std::stringstream" || kind == "std::iostream&";
    if (both && (n == "seekg" || n == "seekp" || n == "clear")) return true;
    bool string = kind == "std::ostringstream" || kind == "std::stringstream";
    if (string && n == "str" && md.getNumParams() == 0) return false;
    bool out = kind.find("std::o") == 0 || kind == "std::stringstream" || kind == "std::fstream" || kind == "std::iostream&";
    if ((n == "flush" && out) || (file && n == "close")) return true;
    return std::nullopt;
  }

  // STN-170 del 1, STN-171: en lokal ström som strömreglerna gäller för
  // (typen är inte en värdetyp genom en trust-fil, se declStmt).
  bool streamRule(const Expr* e) {
    if (localAnyStream(e).empty()) return false;
    const auto* vd = cast<VarDecl>(cast<DeclRefExpr>(e->IgnoreParenImpCasts())->getDecl());
    return types_.whyNotValue(vd->getType()).has_value();
  }

  // STN-21, STN-171: hela villkoret i if och while får vara en inläsning, eller
  // (STN-171, tillägg) operander till &&, || och ! där någon är en inläsning.
  Reason condition(const Expr* e) {
    if (auto in = inputExpr(e)) return inputStatement(*in);
    if (hasInputOperand(e)) return inputOperands(e);
    return effectAllowed(e, false);
  }

  static const Expr* logicalOperand(const Expr* e) {
    e = e->IgnoreParenImpCasts();
    if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr()->IgnoreParenImpCasts();
    return e;
  }

  // STN-171 (tillägg): är någon operand till &&, || och ! (genom parenteser)
  // en inläsning?
  static bool hasInputOperand(const Expr* e) {
    if (e == nullptr) return false;
    const Expr* x = logicalOperand(e);
    if (inputExpr(x)) return true;
    if (const auto* b = dyn_cast<BinaryOperator>(x); b != nullptr && b->isLogicalOp())
      return hasInputOperand(b->getLHS()) || hasInputOperand(b->getRHS());
    if (const auto* u = dyn_cast<UnaryOperator>(x); u != nullptr && u->getOpcode() == UO_LNot)
      return hasInputOperand(u->getSubExpr());
    return false;
  }

  // STN-171 (tillägg): varje operand till &&, || och ! är en inläsning (som en
  // sats) eller ett uttryck utan sidoeffekter. && och || sekvenserar sina
  // operander, och flödesanalyserna följer vägarna genom dem (en operand per
  // block i CFG:n): ett mål läses i en senare operand bara efter inläsningen.
  Reason inputOperands(const Expr* e) {
    const Expr* x = logicalOperand(e);
    if (auto in = inputExpr(x)) return inputStatement(*in);
    if (const auto* b = dyn_cast<BinaryOperator>(x); b != nullptr && b->isLogicalOp()) {
      if (auto r = inputOperands(b->getLHS())) return r;
      return inputOperands(b->getRHS());
    }
    if (const auto* u = dyn_cast<UnaryOperator>(x); u != nullptr && u->getOpcode() == UO_LNot)
      return inputOperands(u->getSubExpr());
    return expr(e);
  }

  // En manipulator för inläsning utan argument (`std::ws`, `std::hex`).
  static bool inputManipulator(const Expr* e) {
    const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
    const auto* fd = dr != nullptr ? dyn_cast<FunctionDecl>(dr->getDecl()) : nullptr;
    if (fd == nullptr || !inSystemHeader(*fd)) return false;
    static const std::set<std::string> names = {"std::ws",  "std::skipws", "std::noskipws", "std::hex",
                                                "std::dec", "std::oct",    "std::boolalpha", "std::noboolalpha"};
    return names.contains(fd->getQualifiedNameAsString());
  }

  // STN-171: ett mål för inläsning: en skalär (inte pekare eller
  // uppräkning) eller en std::string av char; för getline bara strängen.
  static bool readable(QualType t, bool getline) {
    t = t.getNonReferenceType().getCanonicalType();
    if (t.isConstQualified()) return false;
    t = t.getUnqualifiedType();
    if (!getline && (t->isBooleanType() || t->isRealFloatingType() || (t->isIntegerType() && !t->isEnumeralType())))
      return true;
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
    if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::basic_string") return false;
    const TemplateArgument& ch = spec->getTemplateArgs()[0];
    return ch.getKind() == TemplateArgument::Type && ch.getAsType()->isSpecificBuiltinType(BuiltinType::Char_S);
  }

  // STN-171: `in >> a >> b`, `std::getline(in, s[, c])` som sats eller som
  // hela villkoret. Varje mål skrivs som genom `T&` (det kan också bli kvar
  // som det var, om läsningen misslyckas): det läses och skrivs.
  Reason inputStatement(const InputExpr& in) {
    std::string what = in.getline ? "std::getline" : ">>";
    for (const Expr* t : in.targets) {
      if (!in.getline && inputManipulator(t)) continue;
      if (!readable(t->getType(), in.getline))
        return "reads a value of type " + t->getType().getNonReferenceType().getAsString() + " from " + in.stream +
               (in.getline ? " (STN-171: std::getline reads only into a std::string)"
                           : " (STN-171: only scalars other than pointers and enumerations, and std::string)");
      if (!t->isGLValue()) return "reads into a temporary from " + in.stream + " (STN-171)";
      if (auto r = written(t)) return r;
      if (std::optional<Path> target = pathOf(t)) noteWrite(*target);
      else noteUnknownWrite();
      if (const auto* dr = dyn_cast<DeclRefExpr>(t->IgnoreParenImpCasts()))
        if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl()); vd != nullptr && unassigned_.contains(vd))
          return "local variable '" + localName(*vd) + "' is read into before it is assigned (STN-171: a failed read leaves it as it was)";
    }
    if (in.delimiter != nullptr) {
      markRead(in.delimiter);
      if (auto r = expr(in.delimiter)) return r;
    }
    if (in.stream == "std::cin" || in.stream == "std::istream&" || in.stream == "std::iostream&")
      callees_.emplace("input:" + in.stream, Callee{in.stream, "input " + in.stream, true, ""});
    return std::nullopt;
  }

  // STN-170: `out.precision(n)`, `width`, `fill`, `setf`, `unsetf` and
  // `flags` as a statement, on an output stream STN-170 allows: they set the
  // stream's format state as the manipulators do ([ios.base], [basic.ios]).
  // nullopt: not such a call.
  std::optional<Reason> formatStateCall(const Expr* e) {
    const auto* mc = dyn_cast<CXXMemberCallExpr>(e);
    const CXXMethodDecl* md = mc != nullptr ? mc->getMethodDecl() : nullptr;
    if (md == nullptr || !inSystemHeader(*md)) return std::nullopt;
    static const std::set<std::string> names = {"precision", "width", "fill", "setf", "unsetf", "flags"};
    std::string owner = md->getParent()->getQualifiedNameAsString();
    if (!names.contains(md->getNameAsString()) || (owner != "std::ios_base" && owner != "std::basic_ios"))
      return std::nullopt;
    const Expr* root = mc->getImplicitObjectArgument()->IgnoreParenImpCasts();
    std::string stream = standardStream(root);
    if (stream == "std::cin") return std::nullopt;
    if (stream.empty()) stream = streamParameter(root);
    if (stream.empty()) stream = localStream(root);
    if (stream.empty() || stream.find("istream") != std::string::npos || stream.find("ifstream") != std::string::npos)
      return std::nullopt;
    for (const Expr* a : mc->arguments()) {
      markRead(a);
      if (auto r = expr(a)) return Reason(r);
    }
    if (stream != "std::ostringstream" && stream != "std::stringstream")
      callees_.emplace("output:" + stream, Callee{stream, "output " + stream, true, ""});
    return Reason(std::nullopt);
  }

  // as in oneEffectCall, an accessor whose result is only
  // read (`v.begin()` handed to std::accumulate) is a read of its object
  // in an inserted value too.
  void markReadAccesses(const Expr* e) {
    std::function<void(const Stmt*)> find = [&](const Stmt* s) {
      if (s == nullptr || isa<LambdaExpr>(s)) return;
      if (const auto* c = dyn_cast<CallExpr>(s); c != nullptr && mayHaveEffect(c->getDirectCallee()) && readAccess(*c))
        readCalls_.insert(c);
      for (const Stmt* k : s->children()) find(k);
    };
    find(e);
  }

  Reason outputStatement(const OutputChain& c) {
    const bool wide = c.stream == "std::wcout" || c.stream == "std::wcerr" || c.stream == "std::wclog";
    for (const OutputStep& step : c.steps) {
      const Expr* a = step.inserted;
      markReadAccesses(a);
      // STN-171 (2b): `out << in.rdbuf();` kopierar resten av en lokal
      // inström. Bara som enda insättning, och pekaren lämnar aldrig
      // uttrycket. `in` är en lokal av en annan typ än varje utström, så
      // de är olika objekt.
      if (const Expr* in = step.userInserter == nullptr ? rdbufSource(a) : nullptr; in != nullptr && streamRule(in)) {
        if (c.steps.size() != 1)
          return std::string("inserts in.rdbuf() together with other values (STN-171: only as the only insertion)");
        const auto* inRef = cast<DeclRefExpr>(in->IgnoreParenImpCasts());
        const auto* outRef = dyn_cast<DeclRefExpr>(c.root->IgnoreParenImpCasts());
        if (outRef != nullptr && outRef->getDecl() == inRef->getDecl())
          return "inserts the buffer of '" + inRef->getDecl()->getNameAsString() +
                 "' into itself (STN-171: it would read what it writes)";
        markWrite(in);  // läspositionen flyttas
        continue;
      }
      if (step.userInserter != nullptr) {
        // En egen inserterare (STN-170): ett vanligt anrop som läser värdet;
        // anroparen är Stone bara om inserteraren är det.
        if (auto r = recordCallee(*step.userInserter)) return r;
        markRead(a);
        if (auto r = expr(a)) return r;
        continue;
      }
      if (manipulator(a)) continue;
      if (const CallExpr* m = manipulatorCall(a)) {
        if (auto r = expr(m->getArg(0))) return r;
        continue;
      }
      if (const CallExpr* q = quotedCall(a)) {
        for (const Expr* arg : q->arguments()) {
          if (literalChoice(arg)) {
            if (auto r = choiceConditions(arg)) return r;
            continue;
          }
          markRead(arg);
          if (auto r = expr(arg)) return r;
        }
        continue;
      }
      if (const auto* mc = dyn_cast<CXXMemberCallExpr>(a->IgnoreParenImpCasts());
          mc != nullptr && mc->getMethodDecl() != nullptr && mc->getMethodDecl()->getNameAsString() == "rdbuf")
        return std::string("inserts the buffer of a stream that is not a local input stream (STN-171: its buffer may be "
                           "the program's own, or the same as the output's)");
      if (!insertable(a, wide) && cStringSource(a)) {
        // a `const char*` whose text is known to be terminated and
        // alive (cStringSource); the loan model follows c_str().
        markRead(a);
        // a char array read through its decay (literalArray, a
        // `const char (&)[N]` parameter): the array itself is what is used.
        const Expr* used = a;
        for (;;) {
          const auto* ic = dyn_cast<ImplicitCastExpr>(used->IgnoreParens());
          if (ic == nullptr || (ic->getCastKind() != CK_NoOp && ic->getCastKind() != CK_ArrayToPointerDecay)) break;
          used = ic->getSubExpr();
          if (ic->getCastKind() == CK_ArrayToPointerDecay) break;
        }
        if (auto r = expr(used)) return r;
        continue;
      }
      if (!insertable(a, wide))
        return "inserts a value of type " + a->getType().getNonReferenceType().getAsString() + " into " + c.stream +
               " (STN-170: only scalars, std::string, std::string_view, literals, manipulators, std::filesystem::path, "
               "std::bitset and std::complex of a floating-point type)";
      if (literalChoice(a)) {
        if (auto r = choiceConditions(a)) return r;
        continue;
      }
      // a sys_time near the minimum of a 64-bit count overflows in
      // the library; an assumption in the verdict, as a view's bounds are.
      if (const auto* tp = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
              a->getType().getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl())) {
        bool pre = false;
        if (tp->getSpecializedTemplate()->getQualifiedNameAsString() == "std::chrono::time_point" &&
            outputTimePoint(*tp, pre) && pre) {
          const std::string what = "operator<<(sys_time) with the start of its day in range";
          callees_.emplace("precondition:" + what, Callee{what, "precondition " + what, true, ""});
        }
      }
      // a wide string literal into a wide stream, static text like
      // an ordinary one.
      if (const auto* lit = dyn_cast<StringLiteral>(a->IgnoreParenImpCasts()); wide && lit != nullptr && lit->isWide())
        continue;
      markRead(a);
      if (auto r = expr(a)) return r;
    }
    if (c.stream != "std::ostringstream" && c.stream != "std::stringstream")  // en sträng: typen redovisas vid deklarationen
      callees_.emplace("output:" + c.stream, Callee{c.stream, "output " + c.stream, true, ""});
    return std::nullopt;
  }

  // STN-17 (memset över hela objektet): varje skalär i t (fält, baser,
  // element) är ett heltal, tecken, flyttal, bool eller enum. `wide`: någon
  // av dem är bool, enum eller flyttal (där bara byten 0 ger ett giltigt
  // värde). Annars skälet.
  std::optional<std::string> memsetScalars(QualType t, bool& wide) const {
    t = t.getCanonicalType().getUnqualifiedType();
    if (const auto* a = dyn_cast<ConstantArrayType>(t.getTypePtr())) return memsetScalars(a->getElementType(), wide);
    if (t->isBooleanType() || t->isEnumeralType() || t->isRealFloatingType()) {
      wide = true;
      return std::nullopt;
    }
    if (t->isIntegerType()) return std::nullopt;
    if (t->isPointerType() || t->isMemberPointerType() || t->isNullPtrType())
      return "a pointer (" + t.getAsString() + ")";
    if (t->isReferenceType()) return "a reference";
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition()) return "a value of type " + t.getAsString();
    for (const CXXBaseSpecifier& b : rd->getDefinition()->bases())
      if (auto r = memsetScalars(b.getType(), wide)) return r;
    for (const FieldDecl* f : rd->getDefinition()->fields())
      if (auto r = memsetScalars(f->getType(), wide)) return r;
    return std::nullopt;
  }

  // STN-17 (memset över hela objektet), som egen sats: `std::memset(&x, c,
  // sizeof x)` skriver hela x. Formen (memsetWhole), en trivialt kopierbar typ
  // utan pekare, och byten 0 om något i x är bool, enum eller flyttal.
  Reason memsetStmt(const CallExpr& c) {
    const ASTContext& ctx = types_.context();
    auto m = memsetWhole(c);
    if (!m)
      return std::string("memset over something other than a whole local or reference parameter: the first argument "
                         "shall be &x (or an array x), the size sizeof x or sizeof(T) (STN-17, memset of a whole object)");
    const VarDecl* x = m->first;
    std::string name = "'" + x->getNameAsString() + "'";
    QualType t = x->getType().getNonReferenceType();
    if (t.isConstQualified()) return "memset over " + name + ", which is const (STN-17, memset of a whole object)";
    if (!t.isTriviallyCopyableType(ctx))
      return "memset over " + name + " of type " + types_.typeName(t) +
             ", which is not trivially copyable (STN-17, memset of a whole object)";
    bool wide = false;
    if (auto r = memsetScalars(t, wide))
      return "memset over " + name + ", which holds " + *r +
             (r->starts_with("a pointer") ? ": all bits zero is not surely null" : "") + " (STN-17, memset of a whole object)";
    const Expr* value = c.getArg(1);
    std::optional<llvm::APSInt> v = value->IgnoreParenImpCasts()->getIntegerConstantExpr(ctx);
    if (wide && (!v || *v != 0))
      return "memset over " + name + " with a byte that may not be 0, while it holds a bool, an enumeration or a "
             "floating-point value (STN-17, memset of a whole object: only 0 is valid there)";
    markRead(value);
    if (auto r = expr(value)) return r;
    if (auto r = written(m->second)) return r;
    if (std::optional<Path> target = pathOf(m->second)) noteWrite(*target);
    else noteUnknownWrite();
    unassigned_.erase(x);
    return recordCallee(*memsetFunction(c));  // betrodd via std.trust (std::memset)
  }

  // STN-39 (omtolkning av bitar): källans skalärer har inga utfyllnadsbitar.
  // Källan och målet: heltal, tecken, bool, enum eller flyttal utom long
  // double, eller arrayer av dem. Att bitarna är ett värde av målet (bool,
  // enum utan fast typ) prövar Silver (SLV-11). Flyttal ger antagandet
  // `iec559 T`.
  static std::optional<QualType> punScalar(QualType t) {
    t = t.getCanonicalType().getUnqualifiedType();
    while (const auto* a = dyn_cast<ConstantArrayType>(t.getTypePtr()))
      t = a->getElementType().getCanonicalType().getUnqualifiedType();
    if (t->isIntegralOrEnumerationType() ||
        (t->isRealFloatingType() && !t->isSpecificBuiltinType(BuiltinType::LongDouble)))
      return t;
    return std::nullopt;
  }
  Reason punTypes(QualType to, QualType from, const std::string& what) {
    const ASTContext& ctx = types_.context();
    from = from.getUnqualifiedType();
    to = to.getUnqualifiedType();
    std::optional<QualType> f = punScalar(from);
    if (!f)
      return what + " reinterprets a value of type " + types_.typeName(from) +
             ": the source shall be an integer, character, bool, enumeration or floating-point type (not long double), "
             "or an array of them, without padding (STN-39, reinterpreting bits)";
    // bool och en enum utan fast typ har bitmönster som inte är värden; vilka
    // bitar som kommer beror på värdet, så Silver prövar det (SLV-11), som för
    // static_cast till en enum.
    std::optional<QualType> t = punScalar(to);
    if (!t)
      return what + " gives a value of type " + types_.typeName(to) +
             ": the target shall be an integer, character, bool, enumeration or floating-point type (not long "
             "double), or an array of them (STN-39, reinterpreting bits)";
    if (ctx.getTypeSizeInChars(to) != ctx.getTypeSizeInChars(from))
      return what + " between " + types_.typeName(from) + " and " + types_.typeName(to) +
             " of different sizes (STN-39, reinterpreting bits)";
    for (QualType q : {*f, *t})
      if (q->isRealFloatingType()) {
        std::string n = "iec559 " + q.getAsString(ctx.getPrintingPolicy());
        callees_.emplace("iec559:" + n, Callee{n, n, true, ""});
      }
    return std::nullopt;
  }

  // STN-17, STN-39 (memcpy och memmove över hela objekt), som egen sats:
  // `std::memcpy(&x, &y, sizeof x)` är `x = y`. Samma trivialt kopierbara typ
  // utan pekare, eller en omtolkning (punTypes). memcpy: x och y är inte
  // samma objekt.
  Reason memcpyStmt(const CallExpr& c) {
    const ASTContext& ctx = types_.context();
    std::string fn = c.getDirectCallee()->getName().str();
    std::string rule = " (STN-17, " + fn + " of a whole object)";
    auto m = memcpyWhole(c);
    if (!m)
      return fn + " other than between whole objects: the first argument shall be &x (or an array x) for a local or "
                  "reference parameter x, the second &y (or an array y, or a string literal), the size sizeof of "
                  "one of them or of their type" + rule;
    std::string name = "'" + m->x->getNameAsString() + "'";
    QualType tx = m->x->getType().getNonReferenceType();
    QualType ty = m->y != nullptr ? m->y->getType().getNonReferenceType() : m->literal->getType();
    if (tx.isConstQualified()) return fn + " into " + name + ", which is const" + rule;
    if (!m->move && m->y == m->x)
      return fn + " from " + name + " to itself: the objects shall not overlap (memmove allows it)" + rule;
    bool same = ctx.hasSameUnqualifiedType(tx, ty);
    if (!same && m->literal != nullptr) {
      const auto* a = dyn_cast<ConstantArrayType>(tx.getCanonicalType().getTypePtr());
      same = a != nullptr && a->getElementType().getCanonicalType().getUnqualifiedType() == ctx.CharTy &&
             ctx.getTypeSizeInChars(tx) == ctx.getTypeSizeInChars(ty);
      if (!same) return fn + " into " + name + " from a string literal of another size or type" + rule;
    }
    if (same) {
      if (!tx.isTriviallyCopyableType(ctx))
        return fn + " into " + name + " of type " + types_.typeName(tx) + ", which is not trivially copyable" + rule;
      bool wide = false;
      if (auto r = memsetScalars(tx, wide))
        return fn + " into " + name + ", which holds " + *r +
               (r->starts_with("a pointer") ? ": a byte copy of a pointer is a loan the loan model does not follow" : "") +
               rule;
    } else if (auto r = punTypes(tx, ty, fn + " into " + name)) {
      return r;
    }
    if (m->yRef != nullptr) markRead(m->yRef);
    if (auto r = written(m->xRef)) return r;
    if (std::optional<Path> target = pathOf(m->xRef)) noteWrite(*target);
    else noteUnknownWrite();
    unassigned_.erase(m->x);
    return recordCallee(*memcpyFunction(c));  // betrodd via std.trust
  }

  Reason exprStmt(const Expr* e) {
    if (e == nullptr) return std::nullopt;
    // A call as a statement is the expression being checked (currentCall).
    CurrentExpr current(currentExpr_, e);
    e = e->IgnoreParens();
    if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr()->IgnoreParens();
    if (auto chain = outputChain(e)) return outputStatement(*chain);
    if (auto r = formatStateCall(e)) return *r;
    if (auto in = inputExpr(e)) return inputStatement(*in);  // STN-171
    if (const auto* c = dyn_cast<CallExpr>(e); c != nullptr && memsetFunction(*c) != nullptr) return memsetStmt(*c);
    if (const auto* c = dyn_cast<CallExpr>(e); c != nullptr && memcpyFunction(*c) != nullptr) return memcpyStmt(*c);
    if (const auto* b = dyn_cast<BinaryOperator>(e)) {
      if (b->getOpcode() == BO_Comma)  // sekvenserad: varje led är en "sats"
        return all(exprStmt(b->getLHS()), exprStmt(b->getRHS()));
      // STN-39: p += n och p -= n är pekararitmetik, som p + n.
      if (b->isCompoundAssignmentOp() && b->getLHS()->getType()->isPointerType() &&
          !iteratorStep(b->getLHS(), b->getRHS()) &&
          !(b->getOpcode() == BO_AddAssign && viewFieldStep(b->getLHS(), b->getRHS(), true)))
        return "pointer arithmetic or ordering: " + b->getOpcodeStr().str();
      if (b->isAssignmentOp()) return assignment(b->getLHS(), b->getRHS());
    }
    if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->isIncrementDecrementOp()) {
      if (u->getSubExpr()->getType()->isPointerType() &&  // STN-39: ++p är pekararitmetik
          !isStdIteratorPointer(u->getSubExpr()->getType()) && !positions_.steps.contains(u))
        return std::string("pointer arithmetic or ordering: ") + (u->isIncrementOp() ? "++" : "--") +
               (localPointerFromArray(u->getSubExpr()) ? kArrayFormsHint : "");
      if (auto r = written(u->getSubExpr())) return r;
      if (auto p = pathOf(u->getSubExpr())) noteWrite(*p);
      else noteUnknownWrite();
      return std::nullopt;
    }
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e); oc != nullptr && isMemberwiseAssign(oc)) {
      // STN-68: en implicit tilldelning kan ersätta ägda värden (behållare).
      if (!oc->getDirectCallee()->isTrivial())
        if (auto r = recordUserCode(*oc->getDirectCallee())) return r;
      return assignment(oc->getArg(0), oc->getArg(1));
    }
    if (auto [el, x] = bitWrite(e); el != nullptr) return assignment(el, x);  // v[i] = b på vector<bool>
    if (const auto* c = dyn_cast<ExplicitCastExpr>(e); c != nullptr && c->getCastKind() == CK_ToVoid)
      return exprStmt(c->getSubExpr());  // (void)f(x): som f(x)
    // Ett anrop vars kastade resultat bara bär lån (en iterator, ett
    // pair<iterator, bool>): resultatet dör i satsen. Anropet granskas som
    // vanligt; dess låneeffekter kontrolleras av lånemodellen.
    if (const auto* call = dyn_cast<CallExpr>(e->IgnoreImplicit());
        call != nullptr && !types_.isValueType(call->getType()) && types_.isLoanValue(call->getType())) {
      auto parts = callParts(call);
      if (!parts) return parts.error();
      // STN-21: the accessors among its arguments, as in effectAllowed.
      std::vector<const Expr*> access = oneEffectCall(e).access;
      for (const Expr* a : access) effectGranted_.insert(a);
      Reason r = callWith(*parts, true);
      for (const Expr* a : access) effectGranted_.erase(a);
      return r;
    }
    return effectAllowed(e);
  }

  // `lhs = rhs` (även op=): rhs får vara ett anrop med sidoeffekt, men dess
  // T&-argument får inte överlappa tilldelningsmålet.
  Reason assignment(const Expr* lhs, const Expr* rhs) {
    // a local polymorphic value is assigned only from its own class.
    if (const CXXRecordDecl* cls = lhs->getType()->getAsCXXRecordDecl();
        cls != nullptr && cls->hasDefinition() && cls->isPolymorphic() && ownPolymorphic(lhs))
      if (auto r = polymorphicSource(*cls, rhs)) return r;
    // STN-123: tilldelning är en kopia; målet är aldrig const.
    if (types_.writableView(lhs->getType()) && !readView(lhs))
      if (std::optional<QualType> t = constView(rhs))
        return "copy of a const " + types_.typeName(*t) +
               " gives write access (its const is shallow; only reads are allowed)";
    if (auto r = written(lhs)) return r;
    if (std::optional<Path> target = pathOf(lhs)) noteWrite(*target);
    else noteUnknownWrite();
    markRead(rhs);  // a = v[i] för structar: rhs binds till const T&, ingen lvalue->rvalue
    Reason r = effectAllowed(rhs);
    return r;
  }

  // Vänsterledet i en tilldelning (eller operand till ++): genom en accessor
  // är det en skrivning till behållaren, som då måste vara en väg.
  Reason written(const Expr* lhs) {
    // STN-76: s[1] = 9 med en egen int& operator[]: anropet får ändra s (som
    // ändå skrivs), och målet är hela s.
    if (const auto* call = dyn_cast<CallExpr>(stripNoOp(lhs)); call != nullptr && call->getDirectCallee() != nullptr &&
                                                                returnsMemberRefChecked(*call->getDirectCallee())) {
      if (auto r = effectAllowed(lhs)) return r;
      if (!pathOf(lhs)) return "assignment through a method needs a variable or field as object";
      return std::nullopt;
    }
    // STN-133: m[k] = v, ++m[w], m[k].f = v: insättningen och skrivningen
    // ändrar båda m, som ska vara en väg. Nyckeln granskas som argument.
    if (const CallExpr* ins = insertingRoot(lhs)) effectGranted_.insert(ins);
    if (accessorRoot(lhs) != nullptr) {
      markWrite(lhs);
      if (auto r = expr(lhs)) return r;
      if (!pathOf(lhs)) return "assignment through an accessor needs a variable or field as object";
      return std::nullopt;
    }
    return expr(lhs);
  }

  // Anropet m[k] längst in i m[k], m[k].f, m[k][i] (fält och accessorer,
  // inte ->), annars nullptr.
  const CallExpr* insertingRoot(const Expr* e) const {
    e = stripNoOp(e);
    while (true) {
      if (const auto* m = dyn_cast<MemberExpr>(e)) {
        if (m->isArrow() || !isa<FieldDecl>(m->getMemberDecl())) return nullptr;
        e = stripNoOp(m->getBase());
        continue;
      }
      if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e);
          oc != nullptr && oc->getOperator() == OO_Arrow)
        return nullptr;
      if (const Expr* object = accessorObject(e)) {
        e = stripNoOp(object);
        continue;
      }
      break;
    }
    const auto* call = dyn_cast<CallExpr>(e);
    if (call == nullptr || call->getDirectCallee() == nullptr || !types_.libraryInsertingAccessor(*call->getDirectCallee()))
      return nullptr;
    return call;
  }

  // Som effectAllowed, men i `c ? a : b` gäller det varje gren för sig: bara en
  // av dem körs, efter villkoret (STN-76: `return c ? x : v[0];`).
  Reason effectAllowedInBranches(const Expr* e) {
    const Expr* inner = stripNoOp(e);
    if (const auto* w = dyn_cast<ExprWithCleanups>(inner)) inner = stripNoOp(w->getSubExpr());
    if (const auto* c = dyn_cast<ConditionalOperator>(inner)) {
      if (auto r = expr(c->getCond())) return r;
      if (auto r = effectAllowedInBranches(c->getTrueExpr())) return r;
      return effectAllowedInBranches(c->getFalseExpr());
    }
    return effectAllowed(e);
  }

  // the outermost simple assignment of e (=) to a number, bool or
  // enumerator, through parentheses, the read of its value and conversions
  // between numbers; otherwise nullptr.
  static const BinaryOperator* valueAssignment(const Expr* e) {
    if (e == nullptr) return nullptr;
    for (;;) {
      if (const auto* p = dyn_cast<ParenExpr>(e)) e = p->getSubExpr();
      else if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
      else if (const auto* ic = dyn_cast<ImplicitCastExpr>(e);
               ic != nullptr && (ic->getCastKind() == CK_LValueToRValue || ic->getCastKind() == CK_NoOp ||
                                 (ic->getType()->isArithmeticType() && ic->getSubExpr()->isPRValue() &&
                                  ic->getSubExpr()->getType()->isArithmeticType())))
        e = ic->getSubExpr();
      else break;
    }
    const auto* b = dyn_cast<BinaryOperator>(e);
    if (b == nullptr || b->getOpcode() != BO_Assign) return nullptr;  // simple = only
    QualType t = b->getLHS()->getType();
    if (!t->isArithmeticType() && !t->isEnumeralType()) return nullptr;
    return b;
  }

  // the outermost &&, ||, ?: or comma of e, through parentheses and
  // conversions between scalar values, when the operator gives a scalar
  // prvalue; otherwise nullptr.
  static const Expr* sequencedTop(const Expr* e) {
    if (e == nullptr) return nullptr;
    for (;;) {
      if (const auto* p = dyn_cast<ParenExpr>(e)) e = p->getSubExpr();
      else if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
      else if (const auto* ic = dyn_cast<ImplicitCastExpr>(e);
               ic != nullptr && ic->getSubExpr()->isPRValue() && ic->getType()->isArithmeticType() &&
               ic->getSubExpr()->getType()->isArithmeticType())
        e = ic->getSubExpr();
      else break;
    }
    if (!e->isPRValue() || !e->getType()->isArithmeticType()) return nullptr;
    if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && (b->isLogicalOp() || b->getOpcode() == BO_Comma))
      return b;
    if (isa<ConditionalOperator>(e)) return e;
    return nullptr;
  }

  // Granska e där den yttersta noden (genom genomskinliga omslag som
  // implicita casts och temporärer) får vara ett anrop med sidoeffekt.
  // assignValue: an assignment whose value is used may be the outermost
  // node (not in a condition: `if ((a = b))` stays rejected).
  Reason effectAllowed(const Expr* e, bool assignValue = true) {
    // STN-21: &&, ||, ?: and the comma operator sequence their
    // operands ([expr.log.and], [expr.log.or], [expr.cond], [expr.comma]):
    // each operand is evaluated, side effects included, before the next one
    // starts. At the outermost node of a scalar value each operand is
    // therefore a place of its own for one call with a side effect.
    // STN-20: `a = b = 0;`, `return n = 3;`: an assignment of a number
    // whose value is used where a call with a side effect may stand. The
    // right operand is sequenced before the left and before the store
    // ([expr.ass]/1), and the value is the left operand after the store: as
    // the statement `a = b;` followed by a read of a.
    if (const auto* a = assignValue ? valueAssignment(e) : nullptr) {
      if (auto r = assignment(a->getLHS(), a->getRHS())) return r;
      markRead(a->getLHS());
      return std::nullopt;
    }
    if (const Expr* seq = sequencedTop(e)) {
      if (const auto* c = dyn_cast<ConditionalOperator>(seq)) {
        if (auto r = effectAllowed(c->getCond(), false)) return r;
        if (auto r = effectAllowed(c->getTrueExpr(), assignValue)) return r;
        return effectAllowed(c->getFalseExpr(), assignValue);
      }
      const auto* b = cast<BinaryOperator>(seq);
      bool logical = b->isLogicalOp();
      if (auto r = effectAllowed(b->getLHS(), assignValue && !logical)) return r;
      return effectAllowed(b->getRHS(), assignValue && !logical);
    }
    // STN-21: ett enda anrop med sidoeffekt någon annanstans i det
    // fullständiga uttrycket får den rätt som yttersta noden har. Övriga anrop
    // granskas som förut (utan rätten), så ett andra anrop med sidoeffekt
    // underkänns där. Annars: skälet, som meddelandet får med sig.
    std::string savedWhy = std::move(oneCallWhy_);
    oneCallWhy_.clear();
    const Expr* granted = nullptr;
    std::vector<const Expr*> access;
    if (e != nullptr) {
      OneCall one = oneEffectCall(e);
      if (one.call != nullptr) effectGranted_.insert(granted = one.call);
      else oneCallWhy_ = std::move(one.why);
      access = std::move(one.access);
      for (const Expr* a : access) effectGranted_.insert(a);
    }
    effectOk_ = true;
    Reason r = expr(e);
    effectOk_ = false;
    if (granted != nullptr) effectGranted_.erase(granted);
    for (const Expr* a : access) effectGranted_.erase(a);
    oneCallWhy_ = std::move(savedWhy);
    return r;
  }

  // STN-21: kan anropet ändra något eller nå en port? Syntaktiskt och
  // försiktigt: en icke-const eller virtuell metod, en parameter T&, T&& eller
  // pekare till icke-const, variadiskt, eller ingen känd funktion.
  static bool mayHaveEffect(const FunctionDecl* fd) {
    if (fd == nullptr || fd->isVariadic()) return true;
    if (const auto* md = dyn_cast<CXXMethodDecl>(fd); md != nullptr && md->isInstance() &&
                                                       (!md->isConst() || md->isVirtual()))
      return true;
    for (const ParmVarDecl* p : fd->parameters()) {
      QualType t = p->getType();
      if (t->isRValueReferenceType()) return true;
      if (t->isLValueReferenceType() && !t.getNonReferenceType().isConstQualified()) return true;
      if (t->isPointerType() && !t->getPointeeType().isConstQualified()) return true;
    }
    return false;
  }

  // STN-20: a std accessor (begin, end, front, operator[], find, ...;
  // a non-virtual member or a free std function that summaries/std.txt says
  // only reads or gives access, `reads`/`access`) changes nothing, also on a
  // non-const object, and the order between two of them does not matter.
  // Writes through what it returns are separate operations (an assignment,
  // ++, a call that takes the element as T&), checked as such; the loan
  // model follows the borrow.
  bool accessorCall(const FunctionDecl* fd) const {
    if (fd == nullptr || fd->isVariadic()) return false;
    if (!fd->getASTContext().getSourceManager().isInSystemHeader(fd->getLocation())) return false;
    if (const auto* md = dyn_cast<CXXMethodDecl>(fd)) {
      if (!md->isInstance() || md->isVirtual()) return false;
      // [range.access]: std::ranges::begin(r), end, cbegin, cend
      // (customization point objects) give an iterator into r, as
      // std::begin(r) (std.txt `free begin ...: access`).
      if (md->getOverloadedOperator() == OO_Call) {
        std::string cls = md->getParent()->getQualifiedNameAsString();
        for (const char* cpo : {"_Begin", "_End", "_CBegin", "_CEnd"})
          if (cls == std::string("std::ranges::__access::") + cpo || cls == std::string("std::ranges::__cust_access::") + cpo)
            return true;
      }
    } else {
      // A free function: its arguments are only the object (std::begin(c)).
      for (const ParmVarDecl* p : fd->parameters())
        if (p->getType()->isRValueReferenceType() || p->getType()->isPointerType()) return false;
    }
    return types_.libraryReads(*fd);
  }

  // an accessor call whose result is only read: the element is read
  // (lvalue-to-rvalue), or the iterator is compared, subtracted or handed to
  // a std function that only reads its range (std.txt `reads`/`access`:
  // find, count, max_element, distance). Writes through the result (an
  // algorithm that writes, `*it = x`, a T& argument) keep the call a side
  // effect.
  bool readAccess(const CallExpr& c) {
    if (!accessorCall(c.getDirectCallee())) return false;
    ASTContext& ctx = c.getDirectCallee()->getASTContext();
    const Stmt* child = &c;
    for (;;) {
      auto parents = ctx.getParents(*child);
      if (parents.size() != 1) return false;
      const Stmt* p = parents[0].get<Stmt>();
      if (p == nullptr) return false;
      if (const auto* ic = dyn_cast<ImplicitCastExpr>(p)) {
        if (ic->getCastKind() == CK_LValueToRValue) return true;
        if (ic->getCastKind() != CK_NoOp) return false;
      } else if (const auto* ce = dyn_cast<CXXConstructExpr>(p)) {
        // A copy of the iterator into a by-value parameter.
        if (!ce->getConstructor()->isCopyOrMoveConstructor()) return false;
      } else if (const auto* bo = dyn_cast<BinaryOperator>(p)) {
        return bo->isComparisonOp() || bo->getOpcode() == BO_Sub;
      } else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(p);
                 oc != nullptr && !(oc->getOperator() == OO_Call && oc->getDirectCallee() != nullptr &&
                                    !niebloid(*oc->getDirectCallee()).empty())) {
        const FunctionDecl* f = oc->getDirectCallee();
        if (f == nullptr || !f->getASTContext().getSourceManager().isInSystemHeader(f->getLocation())) return false;
        switch (oc->getOperator()) {
          case OO_EqualEqual: case OO_ExclaimEqual: case OO_Less: case OO_Greater:
          case OO_LessEqual: case OO_GreaterEqual: case OO_Spaceship: case OO_Minus:
            return oc->getNumArgs() == 2;
          default:
            return false;
        }
      } else if (const auto* call = dyn_cast<CallExpr>(p)) {
        const FunctionDecl* f = call->getDirectCallee();
        // A std function that only reads, and no argument that can run code
        // writing what it is given (STN-153, STN-156): `count_if(b, e, f)`
        // with f taking `int&` writes through the iterators.
        // A niebloid (std::ranges::distance) is a free function too.
        return f != nullptr && (!isa<CXXMethodDecl>(f) || !niebloid(*f).empty()) && call->getCallee() != child &&
               f->getASTContext().getSourceManager().isInSystemHeader(f->getLocation()) && readingStdCall(*call, *f);
      } else if (!isa<ParenExpr, MaterializeTemporaryExpr, CXXBindTemporaryExpr, ExprWithCleanups>(p)) {
        return false;
      }
      child = p;
    }
  }

  // Ett anrop till en const-funktion som ändå når en port genom ett
  // argument eller objektet (`query(holder)` med `struct Holder { const
  // Port& port; }`, STN-54): en sidoeffekt som de andra. Som portEffect, men
  // utan temporärer, som inte når något utanför uttrycket. Det yttersta
  // anropet räknas inte: det var tillåtet förut.
  bool argumentReachesPort(const CallExpr& c) {
    const Expr* object = nullptr;
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&c)) object = mc->getImplicitObjectArgument();
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c); oc != nullptr && oc->getNumArgs() > 0 &&
                                                             isa_and_nonnull<CXXMethodDecl>(oc->getDirectCallee()))
      object = oc->getArg(0);
    auto reaches = [&](const Expr* a) {
      return a != nullptr && !isTemporary(a) && moveArg(a) == nullptr && !ownPolymorphic(a) &&
             types_.reachesPort(a->getType(), a == object);
    };
    if (object != nullptr && reaches(object)) return true;
    for (const Expr* a : c.arguments())
      if (a != object && reaches(a)) return true;
    return false;
  }

  static std::string callName(const Expr* c) {
    if (const auto* ce = dyn_cast<CallExpr>(c))
      if (const FunctionDecl* fd = ce->getDirectCallee()) return "'" + displayName(*fd) + "'";
    if (const auto* ce = dyn_cast<CXXConstructExpr>(c)) return "'" + displayName(*ce->getConstructor()) + "'";
    return "a call";
  }

  struct OneCall {
    const Expr* call = nullptr;  // anropet som får rätten
    std::string why;             // varför inget får den (tomt: inget att säga)
    std::vector<const Expr*> access{};  // accessor calls that need no right of their own
  };

  // An accessor whose only non-const operand is its object: every
  // parameter is a value or a const reference (not `value_or(U&&)`). An
  // insert iterator maker (std.txt holdsWhole: back_inserter(c),
  // inserter(c, i)) takes c as T& but only holds it.
  static bool onlyObjectChanges(const FunctionDecl& fd) {
    for (const ParmVarDecl* p : fd.parameters()) {
      QualType t = p->getType();
      if (t->isRValueReferenceType()) return false;
      if (t->isLValueReferenceType() && !t.getNonReferenceType().isConstQualified()) return false;
      if (t->isPointerType() && !t->getPointeeType().isConstQualified()) return false;
    }
    return true;
  }

  // Is the result of c handed straight to top, as an argument or as its
  // object, through conversions, temporaries, copies and the conversion of
  // an iterator to its const form? Then only top can write through it.
  static bool argumentOf(const CallExpr& c, const Expr* top) {
    if (top == nullptr) return false;
    ParentMapContext& pm = c.getDirectCallee()->getASTContext().getParentMapContext();
    const Stmt* at = &c;
    for (;;) {
      DynTypedNodeList ps = pm.getParents(*at);
      if (ps.size() != 1) return false;
      const Stmt* up = ps[0].get<Stmt>();
      if (up == nullptr) return false;
      if (up == top) {
        // An argument or the object of top, not its callee.
        if (const auto* tc = dyn_cast<CallExpr>(top)) return tc->getCallee() != at;
        return isa<CXXConstructExpr>(top);
      }
      if (const auto* ce = dyn_cast<CXXConstructExpr>(up)) {
        if (!(ce->getConstructor()->isCopyOrMoveConstructor() || iteratorConversion(*ce))) return false;
      } else if (const auto* ic = dyn_cast<ImplicitCastExpr>(up)) {
        if (ic->getCastKind() != CK_NoOp && ic->getCastKind() != CK_LValueToRValue &&
            ic->getCastKind() != CK_ConstructorConversion &&
            ic->getCastKind() != CK_UncheckedDerivedToBase && ic->getCastKind() != CK_DerivedToBase)
          return false;
      } else if (const auto* m = dyn_cast<MemberExpr>(up)) {
        // The object of a member call: allowed only when the member call is top.
        DynTypedNodeList mp = pm.getParents(*m);
        if (mp.size() != 1 || mp[0].get<Stmt>() != top) return false;
      } else if (!isa<ParenExpr, MaterializeTemporaryExpr, CXXBindTemporaryExpr, CXXFunctionalCastExpr,
                      ExprWithCleanups>(up)) {
        return false;
      }
      at = up;
    }
  }

  // A std iterator converted to its const form (iterator to const_iterator
  // for `v.insert(v.end(), ...)`): a constructor in a system header of the
  // same class template as its one argument. It copies the position and
  // changes nothing.
  static bool iteratorConversion(const CXXConstructExpr& c) {
    const CXXConstructorDecl* ctor = c.getConstructor();
    if (ctor == nullptr || c.getNumArgs() != 1 ||
        !ctor->getASTContext().getSourceManager().isInSystemHeader(ctor->getLocation()))
      return false;
    const auto* to = dyn_cast<ClassTemplateSpecializationDecl>(ctor->getParent());
    const auto* from = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
        c.getArg(0)->getType()->getAsCXXRecordDecl());
    return to != nullptr && from != nullptr && to != from &&
           to->getSpecializedTemplate()->getCanonicalDecl() == from->getSpecializedTemplate()->getCanonicalDecl();
  }

  // a copy constructor that only reads its source (const T&): one
  // from a system header (std::vector, std::string, std::optional, ...),
  // or one the compiler defines (implicit or `= default`) whose bases and
  // members are copied by such constructors as well. Stone has no globals,
  // so such a copy changes nothing outside the new object: it is a read of
  // its source, which the rest of the rule checks like any other operand.
  // A user-written copy constructor still counts as a call.
  static bool plainCopy(const CXXConstructorDecl* ctor, int depth = 0) {
    if (ctor == nullptr || depth > 16 || !ctor->isCopyConstructor()) return false;
    if (ctor->getNumParams() < 1 ||
        !ctor->getParamDecl(0)->getType().getNonReferenceType().isConstQualified())
      return false;
    if (ctor->getASTContext().getSourceManager().isInSystemHeader(ctor->getLocation())) return true;
    if (!ctor->isDefaulted()) return false;
    const CXXRecordDecl* rd = ctor->getParent();
    auto copies = [&](QualType t) {
      t = t.getCanonicalType();
      while (const ArrayType* at = t->getAsArrayTypeUnsafe()) t = at->getElementType().getCanonicalType();
      if (t->isReferenceType()) return true;  // copies the binding
      const CXXRecordDecl* m = t->getAsCXXRecordDecl();
      if (m == nullptr) return true;  // scalar
      if (!m->hasDefinition()) return false;
      bool any = false;
      for (const CXXConstructorDecl* c : m->getDefinition()->ctors()) {
        if (!c->isCopyConstructor()) continue;
        if (!plainCopy(c, depth + 1)) return false;
        any = true;
      }
      // An implicit copy constructor not declared yet: trivial ones only.
      return any || m->hasTrivialCopyConstructor();
    };
    for (const CXXBaseSpecifier& b : rd->bases())
      if (!copies(b.getType())) return false;
    for (const FieldDecl* f : rd->fields())
      if (!copies(f->getType())) return false;
    return true;
  }

  // Does e (outside lambdas) assign, or apply ++ or --, anywhere?
  static bool writesInside(const Stmt* s) {
    if (s == nullptr || isa<LambdaExpr>(s)) return false;
    if (const auto* u = dyn_cast<UnaryOperator>(s); u != nullptr && u->isIncrementDecrementOp()) return true;
    if (const auto* b = dyn_cast<BinaryOperator>(s); b != nullptr && b->isAssignmentOp()) return true;
    if (const auto* o = dyn_cast<CXXOperatorCallExpr>(s); o != nullptr && (o->isAssignmentOp() ||
        o->getOperator() == OO_PlusPlus || o->getOperator() == OO_MinusMinus))
      return true;
    for (const Stmt* k : s->children())
      if (writesInside(k)) return true;
    return false;
  }

  // Det fullständiga uttrycket e: exakt ett anrop som kan ha sidoeffekt, inte
  // e självt (genom genomskinliga omslag), och resten läser bara sådant som
  // anropet inte kan nå: literaler, konstanter, uppräkningsvärden, och lokala
  // skalärer och värdeparametrar som anropet inte nämner och som ingen
  // referens eller fångst i funktionen lånar (STN-62).
  OneCall oneEffectCall(const Expr* e) {
    // Yttersta noden (genom genomskinliga omslag): redan tillåten.
    const Expr* top = e;
    for (;;) {
      top = stripNoOp(top);
      if (const auto* w = dyn_cast<ExprWithCleanups>(top)) top = w->getSubExpr();
      else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(top)) top = m->getSubExpr();
      else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(top)) top = b->getSubExpr();
      else break;
    }
    std::vector<const Expr*> calls;
    std::vector<const Expr*> access;
    bool opaque = false;
    std::function<void(const Stmt*)> find = [&](const Stmt* s) {
      if (s == nullptr) return;
      if (isa<LambdaExpr, StmtExpr, BlockExpr, CXXNewExpr, CXXDeleteExpr, CXXThrowExpr>(s)) {
        opaque = true;
        return;
      }
      if (const auto* c = dyn_cast<CallExpr>(s);
          c != nullptr && mayHaveEffect(c->getDirectCallee()) && readAccess(*c))
        readCalls_.insert(c);  // objectMode gives const
      else if (c != nullptr && c != top && mayHaveEffect(c->getDirectCallee()) &&
               accessorCall(c->getDirectCallee()) &&
               (onlyObjectChanges(*c->getDirectCallee()) || types_.libraryHoldsWhole(*c->getDirectCallee())) &&
               !argumentReachesPort(*c) && argumentOf(*c, top))
        access.push_back(c);
      else if (c != nullptr && (mayHaveEffect(c->getDirectCallee()) || (c != top && argumentReachesPort(*c))))
        calls.push_back(c);
      if (const auto* c = dyn_cast<CXXConstructExpr>(s); c != nullptr && mayHaveEffect(c->getConstructor()) &&
                                                         !iteratorConversion(*c) && !plainCopy(c->getConstructor()))
        calls.push_back(c);
      for (const Stmt* k : s->children()) find(k);
    };
    find(e);
    // STN-21: an accessor (begin, end, operator[], top, ...; accessorCall)
    // changes nothing by itself, also on a non-const object; it hands out
    // access, and what writes through it is the call it is an argument of.
    // When the only call with a side effect is the outermost node, every
    // accessor is evaluated before that call starts, and nothing else in the
    // expression writes (no assignment, ++ or --): the order between the
    // accessors does not matter (`a.insert(a.end(), b.begin(), b.end())`).
    // They keep their mutable borrow, so the loan model still sees the
    // writes of the outermost call (a range of a inserted into a).
    // Otherwise they count as calls with a side effect, as before.
    if (!opaque && !access.empty()) {
      bool others = false;
      for (const Expr* c : calls) others = others || c != top;
      if (!others && !writesInside(e)) {
        OneCall out;
        out.access = std::move(access);
        return out;
      }
      calls.insert(calls.end(), access.begin(), access.end());
    }
    if (opaque || calls.empty()) return {};
    if (calls.size() > 1)
      return {nullptr, "two calls with side effects in one expression: " + callName(calls[0]) + " and " +
                           callName(calls[1])};
    const Expr* call = calls.front();
    if (top == call) return {};
    std::set<const VarDecl*> named;  // variablerna anropet nämner
    std::function<void(const Stmt*)> names = [&](const Stmt* s) {
      if (s == nullptr) return;
      if (const auto* d = dyn_cast<DeclRefExpr>(s))
        if (const auto* v = dyn_cast<VarDecl>(d->getDecl())) named.insert(v);
      for (const Stmt* k : s->children()) names(k);
    };
    names(call);
    // Skälet: (1) anropet når operanden, (2) en andra
    // sidoeffekt, (3) en operand som regeln inte tillåter. "may change" bara i (1).
    const std::string callee = callName(call);
    auto text = [](const Expr* x) {
      // Ett fält med implicit this heter som i källan (`score_`).
      if (const auto* m = dyn_cast<MemberExpr>(x->IgnoreParenImpCasts()))
        if (const auto* t = dyn_cast<CXXThisExpr>(m->getBase()->IgnoreParenImpCasts()); t != nullptr && t->isImplicit())
          return m->getMemberDecl()->getNameAsString();
      std::string out;
      llvm::raw_string_ostream os(out);
      LangOptions lo;
      lo.CPlusPlus = true;
      x->IgnoreImpCasts()->printPretty(os, nullptr, PrintingPolicy(lo));
      return out;
    };
    auto reaches = [&](const std::string& what) {
      return "the expression also reads '" + what + "', which " + callee + " may change";
    };
    auto notAllowed = [&](const std::string& what) {
      return "next to a call with a side effect only locals and value parameters may be used; " + what;
    };
    // Roten i en kedja av fält: variabeln, this eller annat (nullptr).
    auto memberRoot = [](const Expr* x) -> const Expr* {
      for (;;) {
        x = x->IgnoreParenImpCasts();
        if (const auto* m = dyn_cast<MemberExpr>(x)) x = m->getBase();
        else return x;
      }
    };
    // Anropet är en metod på samma objekt (`s.g() + s.f`, `g() + f`).
    auto callOnThis = [&]() {
      const auto* mc = dyn_cast<CXXMemberCallExpr>(call);
      return mc != nullptr && isa<CXXThisExpr>(memberRoot(mc->getImplicitObjectArgument()));
    };
    // a field of the call's result, or a call without a side
    // effect on it (`h.get().v`, `h.get().v.size()`, `r.error().errors`),
    // reads only what the call returned, after it has returned: no other
    // operand. The arguments of such a call are operands as before.
    auto ofResult = [&](const Expr* x) {
      for (;;) {
        x = x->IgnoreParenImpCasts();
        if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(x)) x = m->getSubExpr();
        else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(x)) x = b->getSubExpr();
        else if (const auto* m = dyn_cast<MemberExpr>(x); m != nullptr && isa<FieldDecl>(m->getMemberDecl()))
          x = m->getBase();
        else if (const auto* mc = dyn_cast<CXXMemberCallExpr>(x);
                 mc != nullptr && mc != call && !mayHaveEffect(mc->getDirectCallee()))
          x = mc->getImplicitObjectArgument();
        else return x == call;
      }
    };
    std::string why;
    std::function<void(const Stmt*)> rest = [&](const Stmt* s) {
      if (s == nullptr || s == call || !why.empty()) return;
      if (const auto* x = dyn_cast<Expr>(s); x != nullptr && (isa<MemberExpr, CXXMemberCallExpr>(x)) && ofResult(x)) {
        if (const auto* mc = dyn_cast<CXXMemberCallExpr>(x))
          for (const Expr* arg : mc->arguments()) rest(arg);
        return;
      }
      if (const auto* u = dyn_cast<UnaryOperator>(s); u != nullptr && u->isIncrementDecrementOp()) {
        why = "the expression has a second side effect ('" + std::string(UnaryOperator::getOpcodeStr(u->getOpcode())) +
              "' on '" + text(u->getSubExpr()) + "')";
        return;
      }
      if (const auto* b = dyn_cast<BinaryOperator>(s); b != nullptr && b->isAssignmentOp()) {
        why = b->getOpcode() == BO_Assign
                  ? "the expression has a second side effect (assignment to '" + text(b->getLHS()) + "')"
                  : "the expression has a second side effect ('" + b->getOpcodeStr().str() + "' on '" +
                        text(b->getLHS()) + "')";
        return;
      }
      if (const auto* u = dyn_cast<UnaryOperator>(s); u != nullptr && u->getOpcode() == UO_Deref) {
        why = notAllowed("'" + text(u) + "' reads through a pointer");
        return;
      }
      if (const auto* u = dyn_cast<UnaryOperator>(s); u != nullptr && u->getOpcode() == UO_AddrOf) {
        why = notAllowed("'" + text(u) + "' takes an address");
        return;
      }
      if (isa<CXXThisExpr>(s)) {
        why = callOnThis() ? reaches("this") : notAllowed("'this' is the object");
        return;
      }
      if (const auto* m = dyn_cast<MemberExpr>(s)) {
        const Expr* root = memberRoot(m);
        const std::string t = text(m);
        if (const auto* d = dyn_cast<DeclRefExpr>(root)) {
          const auto* v = dyn_cast<VarDecl>(d->getDecl());
          if (v != nullptr && named.contains(v)) why = reaches(t);
          else if (v != nullptr && v->getType()->isReferenceType())
            why = notAllowed("'" + t + "' is a field of a reference" + (isa<ParmVarDecl>(v) ? " parameter" : ""));
          else why = notAllowed("'" + t + "' is a field");
        } else if (isa<CXXThisExpr>(root)) {
          why = callOnThis() ? reaches(t) : notAllowed("'" + t + "' is a field of *this");
        } else if (isa<MaterializeTemporaryExpr, CXXTemporaryObjectExpr, CXXFunctionalCastExpr, InitListExpr,
                       CXXBindTemporaryExpr, CXXConstructExpr, CompoundLiteralExpr>(root)) {
          why = notAllowed("'" + text(root) + "' is a temporary object");
        } else {
          why = notAllowed("'" + t + "' is a field of an object that is not a local or value parameter");
        }
        return;
      }
      if (isa<CXXConstructExpr, CXXBindTemporaryExpr, ArraySubscriptExpr, CXXMemberCallExpr>(s)) {
        why = notAllowed("'" + text(cast<Expr>(s)) + "' is an object");
        return;
      }
      if (const auto* d = dyn_cast<DeclRefExpr>(s)) {
        if (const auto* v = dyn_cast<VarDecl>(d->getDecl()); v != nullptr && !unreachedBy(*v, named)) {
          const std::string n = v->getNameAsString();
          if (named.contains(v) || v->getType()->isReferenceType() || !v->hasLocalStorage())
            why = reaches(n);
          else if (!(v->getType()->isIntegralOrEnumerationType() || v->getType()->isRealFloatingType()))
            why = notAllowed("'" + n + "' is not a number");
          else
            why = reaches(n);  // lånad (referens eller fångst i funktionen)
        }
        return;
      }
      for (const Stmt* k : s->children()) rest(k);
    };
    rest(e);
    if (!why.empty()) return {nullptr, why};
    return {call, ""};
  }

  // STN-20, andra stycket: `++`, `--`, `=` eller `op=` inne i ett
  // fullständigt uttryck (`buf[n++] = x`, `const int old = i++`, `a = b = n`,
  // `while (k++ < n)`). Det ändrade är en lokal variabel eller värdeparameter
  // av aritmetisk typ eller uppräkningstyp som inget i funktionen lånar
  // (unreachedBy) och vars namn inte står någon annanstans i uttrycket, och
  // uttrycket har inget anrop med sidoeffekt. Då når inget annat i
  // uttrycket objektet, och varje ordning ger samma resultat. Annars: skälet.
  Reason innerSideEffect(const Expr* op, const Expr* target, const Expr* value, const std::string& opText) {
    const std::string base = "side effect inside expression: " + opText;
    if (pureCondition_) return base + " (in the condition of an assert, which NDEBUG removes)";
    auto notAllowed = [&](const std::string& what) {
      return base + " (only a local variable or value parameter of arithmetic type may change inside an "
                    "expression; " + what + ")";
    };
    const Expr* bare = target->IgnoreParens();
    const auto* dr = dyn_cast<DeclRefExpr>(bare);
    const auto* v = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    QualType t = target->getType();
    if (v == nullptr) {
      std::string what = "the target is not a variable";
      if (isa<MemberExpr>(bare)) what = "the target is a field";
      else if (isa<ArraySubscriptExpr, CXXOperatorCallExpr>(bare)) what = "the target is an element";
      else if (const auto* u = dyn_cast<UnaryOperator>(bare); u != nullptr && u->getOpcode() == UO_Deref)
        what = "the target is reached through a pointer";
      return notAllowed(what);
    }
    const std::string n = "'" + v->getNameAsString() + "'";
    if (v->getType()->isReferenceType()) return notAllowed(n + " is a reference");
    if (t->isPointerType()) return notAllowed(n + " is a pointer");
    if (!v->hasLocalStorage() || isa<DecompositionDecl>(v)) return notAllowed(n + " is not a local variable");
    if (!(t->isIntegralOrEnumerationType() || t->isRealFloatingType()) || t->isBooleanType())
      return notAllowed(n + " is not a number");
    if (dr->refersToEnclosingVariableOrCapture()) return notAllowed(n + " is captured by a lambda");
    if (!unreachedBy(*v, {})) return notAllowed(n + " is borrowed (a reference, a pointer or a capture by reference)");
    ParentMapContext& pm = v->getASTContext().getParentMapContext();
    // `++i` och `i = n` är lvalues: ett resultat som inte bara läses (`int& r
    // = ++i`, `&(i = n)`, ett T&-argument) lånar i utan att unreachedBy ser det.
    if (op->isGLValue()) {
      const Expr* at = op;
      const Expr* up = nullptr;
      for (;;) {
        DynTypedNodeList ps = pm.getParents(*at);
        up = ps.empty() ? nullptr : ps[0].get<Expr>();
        if (up == nullptr || !isa<ParenExpr>(up)) break;
        at = up;
      }
      const auto* c = dyn_cast_or_null<ImplicitCastExpr>(up);
      if (c == nullptr || c->getCastKind() != CK_LValueToRValue)
        return base + " (its result, " + n + " itself, is used as an object, not only read)";
    }
    // Det fullständiga uttrycket: den översta Expr ovanför op. Inte i ett
    // kontrakt (PORK_PRE, PORK_POST ...): det är en utsaga, inte kod.
    const Expr* full = op;
    for (;;) {
      DynTypedNodeList ps = pm.getParents(*full);
      const Expr* up = ps.empty() ? nullptr : ps[0].get<Expr>();
      if (up == nullptr || isa<LambdaExpr, StmtExpr>(up)) break;
      if (const auto* c = dyn_cast<CallExpr>(up);
          c != nullptr && c->getDirectCallee() != nullptr && isContractHelper(*c->getDirectCallee()))
        return base + " (in a contract)";
      full = up;
    }
    unsigned occurs = 0;
    std::string call;
    std::function<void(const Stmt*)> scan = [&](const Stmt* s) {
      if (s == nullptr) return;
      if (const auto* d = dyn_cast<DeclRefExpr>(s); d != nullptr && d->getDecl() == v) ++occurs;
      if (call.empty())
        if (const auto* c = dyn_cast<CallExpr>(s);
            c != nullptr && mayHaveEffect(c->getDirectCallee()) && accessorObject(c) == nullptr)
          call = callName(c);
      if (call.empty())
        if (const auto* c = dyn_cast<CXXConstructExpr>(s); c != nullptr && mayHaveEffect(c->getConstructor()))
          call = callName(c);
      for (const Stmt* k : s->children()) scan(k);
    };
    scan(full);
    if (occurs > 1) return base + " ('" + v->getNameAsString() + "' also occurs elsewhere in the expression)";
    // A call with a side effect cannot reach v: v is a local number that
    // nothing borrows (unreachedBy), its name stands only here, and the
    // result of the operator is only read, so the call gets a copy at most
    // (`std::cout << n++`). The order between the call and the store is then
    // not visible, except to a handler that catches what the call throws and
    // reads v: inside a try block the rule stays as before.
    if (!call.empty() && insideTry(*op, pm))
      return base + " (the expression also has a call with a side effect: " + call + ", inside a try block)";
    if (value != nullptr) {
      markRead(value);
      if (auto r = expr(value)) return r;
    }
    if (std::optional<Path> p = pathOf(target)) noteWrite(*p);
    else noteUnknownWrite();
    return std::nullopt;
  }

  // Is e inside the try block of a try statement (not its handlers) in the
  // function? A lambda or a block in between ends the search.
  static bool insideTry(const Expr& e, ParentMapContext& pm) {
    DynTypedNode at = DynTypedNode::create(e);
    for (;;) {
      DynTypedNodeList ps = pm.getParents(at);
      if (ps.empty()) return false;
      const Stmt* p = ps[0].get<Stmt>();
      if (p == nullptr || isa<LambdaExpr, BlockExpr>(p)) return false;
      if (const auto* t = dyn_cast<CXXTryStmt>(p)) {
        const Stmt* child = at.get<Stmt>();
        if (child == t->getTryBlock()) return true;
      }
      at = ps[0];
    }
  }

  // Kan inget anrop i uttrycket nå v? En konstant, eller en lokal
  // skalär (eller värdeparameter) som anropet inte nämner och som inget i
  // funktionen lånar: varje förekomst läses, skrivs med =, op= eller ++/--,
  // och ingen lambda fångar den med referens.
  bool unreachedBy(const VarDecl& v, const std::set<const VarDecl*>& named) const {
    const VarDecl* init = nullptr;
    if (v.isConstexpr() ||
        (v.getType().isConstQualified() && !v.getType()->isReferenceType() && v.getAnyInitializer(init) != nullptr &&
         init->hasConstantInitialization() && v.getType()->isScalarType()))
      return !named.contains(&v);
    if (!v.hasLocalStorage() || isa<DecompositionDecl>(v) || v.getType()->isReferenceType()) return false;
    QualType t = v.getType();
    if (!(t->isIntegralOrEnumerationType() || t->isRealFloatingType())) return false;
    if (named.contains(&v)) return false;
    if (moveFunction_ == nullptr || !moveFunction_->hasBody()) return false;
    bool borrowed = false;
    ParentMapContext& pm = v.getASTContext().getParentMapContext();
    std::function<void(const Stmt*)> scan = [&](const Stmt* s) {
      if (s == nullptr || borrowed) return;
      if (const auto* l = dyn_cast<LambdaExpr>(s))
        for (const LambdaCapture& c : l->captures())
          if (c.capturesVariable() && c.getCaptureKind() == LCK_ByRef && c.getCapturedVar() == &v) borrowed = true;
      if (const auto* d = dyn_cast<DeclRefExpr>(s); d != nullptr && d->getDecl() == &v) {
        const Stmt* child = d;
        DynTypedNodeList ps = pm.getParents(*d);
        const Stmt* up = ps.empty() ? nullptr : ps[0].get<Stmt>();
        while (up != nullptr && isa<ParenExpr>(up)) {
          child = up;
          DynTypedNodeList q = pm.getParents(*up);
          up = q.empty() ? nullptr : q[0].get<Stmt>();
        }
        // `return k;` (C++23): k blir först ett xvalue (NoOp), sedan läst.
        // En NoOp utan läsning efter (`const int& r = k`, ett const&-argument)
        // binder en referens: lånad.
        if (const auto* c = dyn_cast_or_null<ImplicitCastExpr>(up); c != nullptr && c->getCastKind() == CK_NoOp &&
                                                                    c->isXValue()) {
          DynTypedNodeList q = pm.getParents(*up);
          up = q.empty() ? nullptr : q[0].get<Stmt>();
        }
        bool ok = false;
        if (const auto* c = dyn_cast_or_null<ImplicitCastExpr>(up); c != nullptr && c->getCastKind() == CK_LValueToRValue)
          ok = true;
        else if (const auto* b = dyn_cast_or_null<BinaryOperator>(up); b != nullptr && b->isAssignmentOp() && b->getLHS() == child)
          ok = true;
        else if (const auto* u = dyn_cast_or_null<UnaryOperator>(up); u != nullptr && u->isIncrementDecrementOp())
          ok = true;
        if (!ok) borrowed = true;
      }
      for (const Stmt* k : s->children()) scan(k);
    };
    scan(moveFunction_->getBody());
    return !borrowed;
  }

  // Default-initiering med den triviala standardkonstruktorn lämnar fälten
  // oinitierade (`Vec2 v;`). Värdeinitiering (`Vec2 v{}`, `Vec2()`) nollar.
  static bool isUninitializedConstruct(const Expr* e) {
    const auto* ce = dyn_cast<CXXConstructExpr>(e);
    // LocalCheck 8 (granskning 2026-12-04): en tom klass har inget att initiera.
    return ce != nullptr && ce->getConstructor()->isDefaultConstructor() &&
           ce->getConstructor()->isTrivial() && !ce->requiresZeroInitialization() && hasFields(ce->getType());
  }

  // En skalär utan initierare i den analyserade funktionen (inte i en lambda:
  // analysen gäller bara funktionens egna variabler).
  bool mayBeUnassigned(const VarDecl& vd) const {
    if (analysed_ == nullptr || vd.getInit() != nullptr || vd.getDeclContext() != analysed_) return false;
    QualType t = vd.getType();
    return !t->isReferenceType() && !t->isPointerType() &&
           (t->isIntegralOrEnumerationType() || t->isRealFloatingType());
  }

  // En variabel utan initierare som binds till en referens: clangs analys
  // räknar ett T&-argument som initiering, så det underkänns alltid.
  Reason boundUnassigned(const Path& p) const {
    if (const auto* vd = dyn_cast_or_null<VarDecl>(p.root); vd != nullptr && unassigned_.contains(vd))
      return "local variable '" + vd->getNameAsString() + "' without initializer is bound to a reference";
    return std::nullopt;
  }

  static bool isInitialized(const VarDecl& vd) {
    const Expr* init = vd.getInit();
    return init != nullptr && !isUninitializedConstruct(init->IgnoreImplicit());
  }

  // Namnet i meddelanden; den dolda variabeln i `auto [a, b] = e;` heter `[a, b]`.
  static std::string localName(const VarDecl& vd) {
    const auto* dd = dyn_cast<DecompositionDecl>(&vd);
    if (dd == nullptr) return vd.getNameAsString();
    std::string out = "[";
    for (const BindingDecl* b : dd->bindings()) out += (out.size() > 1 ? ", " : "") + b->getNameAsString();
    return out + "]";
  }

  Reason declStmt(const DeclStmt* ds) {
    for (const Decl* d : ds->decls()) {
      // typedef/using-alias: bara ett namn, utom när typen har en VLA-gräns.
      // Gränsen utvärderas när körningen når deklarationen (C17 6.7.8p3,
      // GNU C++), även om typen aldrig används (STN-14).
      if (const auto* td = dyn_cast<TypedefNameDecl>(d)) {
        if (td->getUnderlyingType()->isVariablyModifiedType())
          return "local type alias '" + td->getNameAsString() + "' has a variable length array bound";
        continue;
      }
      if (isa<StaticAssertDecl>(d)) continue;  // STN-64: bara kompileringstid
      // STN-81: `using std::swap;`, `using namespace std;`: bara namnuppslagning;
      // anropen granskas med den funktion clang valde.
      if (isa<UsingDecl, UsingDirectiveDecl>(d)) continue;
      // a local enumeration or namespace alias is only names; an
      // enumerator's value is a constant.
      if (isa<EnumDecl, NamespaceAliasDecl, UsingEnumDecl>(d)) continue;
      if (localDataStruct(*d)) continue;  // STN-14: en lokal struct som bara är data
      // a local class definition with member functions, bases or
      // default member initialisers: it sees no automatic variable of the
      // function ([class.local]), so it is an ordinary class whose member
      // functions are checked as any other (as callees where used).
      if (const auto* rd = dyn_cast<CXXRecordDecl>(d);
          rd != nullptr && rd->isThisDeclarationADefinition() && !rd->isUnion() && !rd->isLambda())
        continue;
      const auto* vd = dyn_cast<VarDecl>(d);
      if (vd == nullptr)
        return std::string("unsupported local declaration: ") + d->getDeclKindName();
      // STN-75: en statisk lokal konstant (`static constexpr int t[3] = {...};`)
      // initieras av kompilatorn och ändras aldrig: som en konstant global.
      // Bara med trivial destruktor (inget körs vid programmets slut).
      if (!vd->hasLocalStorage()) {
        QualType t = vd->getType();
        bool constant = !t->isReferenceType() && !staticVariable(*vd) &&
                        (types_.isValueType(t) || types_.isOwnedArray(t)) &&
                        t.isDestructedType() == QualType::DK_none;
        // STN-99: en const värdetyp med konstant initiering (en tom std::vector
        // som returneras när inget annat finns): ingen kod vid första anropet,
        // aldrig ändrad. Destruktorn körs vid programmets slut.
        bool sentinel = !constant && !t->isReferenceType() && t.isConstQualified() &&
                        types_.isValueType(t) && vd->hasConstantInitialization();
        // A const table of a value type built on first use by the library's
        // code only (libraryInitializedConstant): initialized once, never
        // changed, and its initializer cannot come back to this function.
        if (!constant && !sentinel && libraryInitializedConstant(*vd)) sentinel = true;
        if (!constant && !sentinel) return "local variable '" + localName(*vd) + "' has static storage";
        if (sentinel) {
          if (auto r = destroyed(t)) return r;
          if (auto r = expr(vd->getInit())) return r;
          constantStatics_.insert(vd);
        }
        continue;
      }
      if (vd->hasAttr<CleanupAttr>())  // STN-14: en funktion körs vid blockets slut
        return "local variable '" + localName(*vd) + "' has a cleanup function";
      // STN-170 del 1, STN-171: en lokal std::ofstream, std::ostringstream,
      // std::ifstream eller std::istringstream.
      // Bara när typen inte redan är en värdetyp genom en trust-fil (`type
      // std::basic_ostringstream`): då gäller de vanliga reglerna, och
      // lånemodellen följer t.ex. `view()`.
      // [rand.device]: a local std::random_device reads the operating system,
      // like std::cin: its construction and its members are input, not a
      // value type.
      if (randomDevice(vd->getType())) {
        if (auto r = randomDeviceLocal(*vd)) return r;
        continue;
      }
      if (std::string kind = localStreamType(vd->getType()); !kind.empty() && types_.whyNotValue(vd->getType())) {
        if (auto r = streamLocal(*vd, kind)) return r;
        continue;
      }
      if (auto r = destroyed(vd->getType())) return r;  // STN-68: vid blockets slut
      // STN-187: `std::vector<std::string> args(argv, argv + argc);` copies the
      // command line ([basic.start.main]/2: argv[0..argc) are NTMBS); the
      // form was checked with the parameters (argvCopyOf).
      if (vd == argvCopy_) {
        callees_.emplace("input:argv", Callee{"argv", "input argv", true, ""});
        continue;
      }
      if (const CXXRecordDecl* rd = vd->getType()->getAsCXXRecordDecl();
          rd != nullptr && rd->isLambda() &&
          !(types_.valueClosure(*rd) && vd->getInit() != nullptr &&
            !isa<LambdaExpr>(vd->getInit()->IgnoreImplicit()))) {  // an ordinary value
        if (auto r = lambdaVariable(*vd)) return r;
        continue;
      }
      // STN-71: en initializer_list bara som parameter. Som lokal variabel
      // kan dess temporära array dö före den (`l = {3, 4};`).
      // a const local initialised by a braced list
      // (`const auto xs = {1, 2, 3};`): the array lives as long as xs
      // ([dcl.init.list]/6), and const forbids the assignment that would
      // make it dangle. The loan model keeps xs inside the function.
      if (TypeRules::initializerListElement(vd->getType())) {
        const Expr* init = vd->getInit() != nullptr ? vd->getInit()->IgnoreImplicit() : nullptr;
        if (!vd->getType().isConstQualified() || vd->isStaticLocal() || !isa_and_nonnull<CXXStdInitializerListExpr>(init))
          return "local variable '" + localName(*vd) + "' has type " + types_.typeName(vd->getType()) +
                 " (std::initializer_list is only allowed as a parameter), or as a const local initialised by a "
                 "braced list";
        if (auto w = types_.whyNotListElement(vd->getType()))
          return "local variable '" + localName(*vd) + "' has type " + types_.typeName(vd->getType()) + *w;
        if (auto r = expr(init)) return r;
        continue;
      }
      // Lånevärde (iterator, vy, pair med en iterator): lånemodellen följer
      // lånen; här granskas bara initieraren som vanligt.
      if (!vd->getType()->isReferenceType() && !types_.isValueType(vd->getType()) &&
          types_.isLoanValue(vd->getType())) {
        if (!isInitialized(*vd)) return "local variable '" + localName(*vd) + "' is not initialized";
        initializing_ = vd;
        Reason r = effectAllowed(vd->getInit());
        initializing_ = nullptr;
        if (r) return r;
        // STN-39: `auto [end, ec] = std::from_chars(...)`.
        if (const auto* dd = dyn_cast<DecompositionDecl>(vd))
          if (auto b = decomposition(*dd)) return b;
        continue;
      }
      // STN-75: en lokal ägd array ska vara initierad i deklarationen; varje
      // element granskas (också de som fylls i implicit).
      if (vd->getType()->isConstantArrayType()) {
        if (auto w = types_.whyNotOwnedArray(vd->getType()))
          return "local variable '" + localName(*vd) + "' has type " + types_.typeName(vd->getType()) + *w;
        if (vd->getInit() == nullptr) {
          if (outInitStructs_.contains(vd)) continue;  // skrivs helt före varje läsning
          return notInitialized(*vd);
        }
        initializing_ = vd;
        Reason r = arrayElements(vd->getInit());
        initializing_ = nullptr;
        if (r) return r;
        continue;
      }
      // Lokal referens: T& eller const T& till en värdetyp eller en ägd array
      // (se bindReference).
      QualType value = vd->getType();
      const auto* ref = value->getAs<LValueReferenceType>();
      if (ref != nullptr) value = ref->getPointeeType();
      if (auto w = ref != nullptr && value->isConstantArrayType() ? types_.whyNotOwnedArray(value)
                                                                  : types_.whyNotValue(value);
          w && !(ref == nullptr && (types_.polymorphicValue(value) || roots_.contains(vd))))
        return "local variable '" + localName(*vd) + "' has type " +
               types_.typeName(vd->getType()) + *w;
      if (!isInitialized(*vd)) {
        if (outInitStructs_.contains(vd)) continue;  // skrivs före varje läsning (localInitialization)
        if (!mayBeUnassigned(*vd)) return notInitialized(*vd);
        if (maybeUnassigned_.contains(vd))
          return "local variable '" + localName(*vd) + "' may be read before it is assigned";
        unassigned_.insert(vd);
        continue;
      }
      // `int& v = vec[1].age_;`: accessorn i roten är en skrivning till
      // behållaren (en väg), som `vec[1].age_ = 3;` (STN-37), inte ett anrop
      // med sidoeffekt inuti initieraren.
      if (ref != nullptr && !value.isConstQualified()) {
        const Expr* init = vd->getInit();
        if (const auto* w = dyn_cast<ExprWithCleanups>(init)) init = w->getSubExpr();
        init = stripNoOp(init);
        if (accessorObject(init) == nullptr && accessorRoot(init) != nullptr && pathOf(init)) markWrite(init);
      }
      // `const auto& e = *c.begin();`, `const auto& e = c.find(k)->second;`:
      // en const-referens läser bara genom åtkomsten (std.txt: access), som
      // `int e = *c.begin();`. Anropet ändrar inte c; att referensen förblir
      // giltig avgör lånemodellen (bindReference).
      if (ref != nullptr && value.isConstQualified()) {
        const Expr* init = vd->getInit();
        if (const auto* w = dyn_cast<ExprWithCleanups>(init)) init = w->getSubExpr();
        markRead(stripNoOp(init));
      }
      initializing_ = vd;
      Reason r = effectAllowed(vd->getInit());
      initializing_ = nullptr;
      if (r) return r;
      if (ref != nullptr)
        if (auto b = bindReference(*vd)) return b;
      if (const auto* dd = dyn_cast<DecompositionDecl>(vd))
        if (auto b = decomposition(*dd)) return b;
    }
    return std::nullopt;
  }

  // STN-84: `auto [a, b] = e;`. Den dolda variabeln (dd) är granskad ovan som
  // en vanlig lokal, kopia eller referens. Varje bindning blir en väg in i
  // den: ett fält (`dd.x`, clangs bindningsuttryck) eller, för tuple-lika
  // typer, resultatet av std::get på dd (ett okänt element av dd, som i
  // range-for över std::map). Inget annat anrop godtas i en hållare.
  Reason decomposition(const DecompositionDecl& dd) {
    // STN-84: `auto&& [a, b]` avvisas, också när det deduceras till T& (lvärde).
    if (const TypeSourceInfo* ts = dd.getTypeSourceInfo(); ts != nullptr && ts->getType()->isReferenceType())
      if (!ts->getTypeLoc().getUnqualifiedLoc().getAs<RValueReferenceTypeLoc>().isNull() ||
          !ts->getType()->getAs<ReferenceType>()->isSpelledAsLValue())
        return "structured binding with auto&&";
    for (const BindingDecl* binding : dd.bindings()) {
      std::string name = "structured binding '" + binding->getNameAsString() + "'";
      if (auto w = types_.whyNotValue(binding->getType()); w && !types_.isLoanValue(binding->getType()))
        return name + " has type " + types_.typeName(binding->getType()) + *w;
      std::optional<Path> path;
      if (const VarDecl* holding = binding->getHoldingVar()) {
        const Expr* init = holding->getInit();
        const auto* get = dyn_cast_or_null<CallExpr>(init ? init->IgnoreImplicit() : nullptr);
        const FunctionDecl* callee = get ? get->getDirectCallee() : nullptr;
        if (callee == nullptr || !inSystemHeader(*callee) || callee->getQualifiedNameAsString() != "std::get")
          return name + " does not use std::get";
        const Expr* object = nullptr;
        if (const auto* mc = dyn_cast<CXXMemberCallExpr>(get)) object = mc->getImplicitObjectArgument();
        else if (get->getNumArgs() == 1) object = get->getArg(0);
        const auto* dr = object ? dyn_cast<DeclRefExpr>(stripNoOp(object)) : nullptr;
        if (dr == nullptr || dr->getDecl() != &dd) return name + " does not name the decomposed object";
        if (auto r = recordCallee(*callee)) return r;
        path = pathOf(dr);
        if (path) path->open = true;
      } else if (const Expr* e = binding->getBinding(); e != nullptr && isa<MemberExpr>(stripNoOp(e))) {
        path = pathOf(e);
      } else {
        return name + " is not a field or a std::get element";
      }
      if (!path) return name + " has no known target";
      path->text = binding->getNameAsString();
      bindingPaths_[binding] = *path;
    }
    return std::nullopt;
  }

  // Vad en lokal referens binds till:
  //  - en temporär: livslängden förlängs, referensen är sin egen rot,
  //  - en väg: referensen är ett annat namn för vägen,
  //  - ett anrop som returnerar en referens och har exakt ett
  //    referensargument/objekt, som är en väg: ett lån av den vägen.
  Reason bindReference(const VarDecl& vd) {
    std::string name = vd.getNameAsString();
    const Expr* init = vd.getInit();
    if (const auto* w = dyn_cast<ExprWithCleanups>(init)) init = w->getSubExpr();
    init = stripNoOp(init);
    if (isa<MaterializeTemporaryExpr>(init)) return std::nullopt;
    // `*c.begin()` har operator* som accessor (på iteratortemporären),
    // men vägen går till c (pathOf).
    if (auto p = pathOf(init); p && (accessorObject(init) == nullptr || dereferencedIteratorSource(init) != nullptr)) {
      if (auto r = boundUnassigned(*p)) return r;
      refs_[&vd] = *p;
      return std::nullopt;
    }
    // STN-36: en icke-const referens ska ha ett känt mål, annars syns inte
    // skrivningarna genom den (G4, `written_`). En const-referens som inte
    // kan lösas upp är sin egen rot: genom den läses bara. Om den kan dingla
    // eller dö avgör lånemodellen (G2).
    const bool readOnly = vd.getType()->getPointeeType().isConstQualified();
    auto reject = [&](std::string why) -> Reason {
      if (readOnly) return std::nullopt;
      return why;
    };
    std::string unbound = "local reference '" + name +
                          "' must be bound to a variable, a field, a temporary or an element";
    auto parts = callParts(init);
    if (!parts) return reject(unbound);
    const Expr* source = nullptr;
    // Ett std-anrop vars resultat enligt sammanfattningarna bara lånar
    // objektet (map::at, map::operator[], vector::front, std::get ...), inte
    // nyckel- eller värdeargumenten. Sidoeffekterna kontrollerades i declStmt.
    if (inSystemHeader(*parts->callee) && types_.borrowsOnlyFirst(*parts->callee) &&
        (parts->object != nullptr || !parts->args.empty())) {
      source = parts->object != nullptr ? parts->object : parts->args.front();
    } else {
      for (const Use& u : usesOf(*parts)) {
        if (u.mode == Mode::value) continue;
        if (source != nullptr) return reject("local reference '" + name + "' may refer to more than one object");
        source = u.e;
      }
    }
    if (source == nullptr) return reject(unbound);
    if (isTemporary(source)) return reject("local reference '" + name + "' may dangle (bound through a temporary)");
    auto container = pathOf(source);
    if (!container) return reject(unbound);
    Path target = *container;
    target.open = true;
    refs_[&vd] = target;
    return std::nullopt;
  }

  // STN-39: `x.data() + x.size()`, båda anropen på samma
  // namngivna objekt x av en sammanhängande std-typ: slutpekaren för x.
  bool endPointer(const BinaryOperator& b) const {
    if (b.getOpcode() != BO_Add || !b.getType()->isPointerType()) return false;
    const auto* d = dyn_cast<CXXMemberCallExpr>(stripNoOp(b.getLHS()));
    const auto* n = dyn_cast<CXXMemberCallExpr>(stripNoOp(b.getRHS()));
    if (d == nullptr || n == nullptr || d->getMethodDecl() == nullptr || n->getMethodDecl() == nullptr ||
        d->getMethodDecl()->getNameAsString() != "data" || n->getMethodDecl()->getNameAsString() != "size" ||
        d->getNumArgs() != 0 || n->getNumArgs() != 0)
      return false;
    const CXXRecordDecl* rd = d->getMethodDecl()->getParent();
    if (rd != n->getMethodDecl()->getParent() || !inSystemHeader(*d->getMethodDecl())) return false;
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd);
    if (spec == nullptr) return false;
    std::string t = spec->getSpecializedTemplate()->getQualifiedNameAsString();
    if (t != "std::basic_string" && t != "std::basic_string_view" && t != "std::vector" && t != "std::array" &&
        t != "std::span")
      return false;
    if (rd->getQualifiedNameAsString() == "std::vector" && spec->getTemplateArgs()[0].getAsType()->isBooleanType())
      return false;
    auto x = pathOf(d->getImplicitObjectArgument()), y = pathOf(n->getImplicitObjectArgument());
    return x && y && !x->open && !y->open && x->root == y->root && x->fields == y->fields;
  }

  std::string sourceOf(const Expr* e) const {
    const ASTContext& ctx = types_.context();
    return Lexer::getSourceText(CharSourceRange::getTokenRange(e->getSourceRange()), ctx.getSourceManager(),
                                ctx.getLangOpts())
        .str();
  }

  // Fältet ptr i std::from_chars_result/to_chars_result, direkt eller som
  // structured binding.
  static bool charsResultPtr(const Expr* e) {
    e = e->IgnoreParens();
    const ValueDecl* field = nullptr;
    if (const auto* m = dyn_cast<MemberExpr>(e)) field = m->getMemberDecl();
    else if (const auto* dr = dyn_cast<DeclRefExpr>(e))
      if (const auto* bd = dyn_cast<BindingDecl>(dr->getDecl()))
        if (const auto* me = dyn_cast_or_null<MemberExpr>(bd->getBinding())) field = me->getMemberDecl();
    const auto* f = dyn_cast_or_null<FieldDecl>(field);
    if (f == nullptr || f->getName() != "ptr") return false;
    std::string n = f->getParent()->getQualifiedNameAsString();
    return n == "std::from_chars_result" || n == "std::to_chars_result";
  }

  // Slutpekaren och ptr får bara vara början eller slutet av ett intervall
  // (std.txt), en operand till == eller !=, eller till - (antal tecken).
  // Aldrig avrefererade, indexerade, flyttade eller sparade: de kan vara slutet.
  Reason boundaryUse(const Expr* e, const std::string& what) {
    ParentMapContext& pm = const_cast<ASTContext&>(types_.context()).getParentMapContext();
    const Expr* at = e;
    for (;;) {
      DynTypedNodeList ps = pm.getParents(*at);
      const Expr* up = ps.empty() ? nullptr : ps[0].get<Expr>();
      if (up == nullptr) break;
      if (isa<ParenExpr>(up)) { at = up; continue; }
      if (const auto* c = dyn_cast<ImplicitCastExpr>(up);
          c != nullptr && (c->getCastKind() == CK_NoOp || c->getCastKind() == CK_LValueToRValue)) {
        at = up;
        continue;
      }
      if (const auto* b = dyn_cast<BinaryOperator>(up);
          b != nullptr && (b->isEqualityOp() || b->getOpcode() == BO_Sub) &&
          b->getLHS()->getType()->isPointerType() && b->getRHS()->getType()->isPointerType())
        return std::nullopt;
      // STN-191: a step from the end that Stone permits (`std::end(a) - 1`).
      if (const auto* b = dyn_cast<BinaryOperator>(up); b != nullptr && positions_.steps.contains(b))
        return std::nullopt;
      if (const auto* c = dyn_cast<CallExpr>(up); c != nullptr && !isa<CXXOperatorCallExpr>(c)) {
        const FunctionDecl* fd = c->getDirectCallee();
        for (unsigned k = 0; fd != nullptr && k < c->getNumArgs(); ++k)
          if (c->getArg(k) == at && inSystemHeader(*fd) && types_.libraryIntervalArg(*fd, k)) return std::nullopt;
      }
      if (const auto* c = dyn_cast<CXXConstructExpr>(up))
        for (unsigned k = 0; k < c->getNumArgs(); ++k)
          if (c->getArg(k) == at && inSystemHeader(*c->getConstructor()) &&
              types_.libraryIntervalArg(*c->getConstructor(), k))
            return std::nullopt;
      break;
    }
    return what + " may be one past the end: it is allowed only as the start or end of a range, or with ==, != or - "
                  "(STN-39)";
  }

  // Uttrycket som granskas just nu (det innersta): anropets plats när ett
  // anrop registreras (Callee::at).
  const Expr* currentExpr_ = nullptr;
  struct CurrentExpr {
    const Expr*& slot;
    const Expr* saved;
    CurrentExpr(const Expr*& s, const Expr* e) : slot(s), saved(s) { slot = e; }
    ~CurrentExpr() { slot = saved; }
  };

  // The call of callee in the expression being checked: under the
  // temporaries and cleanups around it (a niebloid call is a statement of
  // its own: `std::ranges::sort(v, le);`).
  const CallExpr* currentCall(const FunctionDecl& callee) const {
    const Expr* e = currentExpr_;
    for (int depth = 0; e != nullptr && depth < 8; ++depth) {
      e = e->IgnoreParenImpCasts();
      if (const auto* c = dyn_cast<CallExpr>(e))
        return c->getDirectCallee() != nullptr &&
                       c->getDirectCallee()->getCanonicalDecl() == callee.getCanonicalDecl()
                   ? c
                   : nullptr;
      if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
      else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
      else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
      else return nullptr;
    }
    return nullptr;
  }

  std::string callSite() const {
    if (currentExpr_ == nullptr) return "";
    const SourceManager& sm = types_.context().getSourceManager();
    PresumedLoc p = sm.getPresumedLoc(sm.getExpansionLoc(currentExpr_->getBeginLoc()));
    if (p.isInvalid()) return "";
    return llvm::sys::path::filename(p.getFilename()).str() + ":" + std::to_string(p.getLine());
  }

  Reason expr(const Expr* e) {
    if (e != nullptr)
      if (auto pe = portElement(e); pe && types_.isPortArray(pe->field->getType())) {
        for (const CallExpr* c : {static_cast<const CallExpr*>(pe->subscript), static_cast<const CallExpr*>(pe->unwrap)})
          if (const FunctionDecl* fd = c->getDirectCallee())
            callees_.emplace(usrOf(*fd), Callee{displayName(*fd), trustName(*fd), true, ""});
        markRead(pe->index());
        return expr(pe->index());
      }
    CurrentExpr current(currentExpr_, e);
    // Får just den här noden vara ett anrop med sidoeffekt? Genomskinliga
    // omslag skickar rätten vidare (`pass`); alla andra deluttryck får den inte.
    bool effectHere = std::exchange(effectOk_, false);
    if (effectGranted_.erase(e) != 0) effectHere = true;  // STN-85, se eraseRemove
    auto pass = [&](const Expr* sub) {
      effectOk_ = effectHere;
      return expr(sub);
    };

    if (e == nullptr) return std::nullopt;
    // STN-191: std::end(a) on an owned array is one past the end, like the
    // end pointer of STN-39: only a bound of a range, or with ==, != or -
    // (or a step back into the array that Stone permits).
    if (const auto* c = dyn_cast<CallExpr>(e); c != nullptr && !isa<CXXOperatorCallExpr, CXXMemberCallExpr>(c))
      if (auto p = array_positions::position(c, const_cast<ASTContext&>(types_.context())); p && !p->sized && p->at == p->n)
        if (auto r = boundaryUse(c, "the end position '" + sourceOf(c) + "'")) return r;
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e))
      if (auto r = polymorphicAssignment(*oc)) return r;
    // a field of an own exception class, read through the handler's
    // const reference (the fields are value types, checked at the throw).
    if (const auto* me = dyn_cast<MemberExpr>(e)) {
      const auto* base = dyn_cast<DeclRefExpr>(me->getBase()->IgnoreParenImpCasts());
      const auto* f = dyn_cast<FieldDecl>(me->getMemberDecl());
      if (base != nullptr && f != nullptr && caughtNames_.contains(dyn_cast<VarDecl>(base->getDecl())) &&
          !types_.context().getSourceManager().isInSystemHeader(f->getLocation()))
        return std::nullopt;
    }
    // STN-175: undantagsobjektet bara i e.what() (caughtWhat).
    if (const auto* dr = dyn_cast<DeclRefExpr>(e); dr != nullptr && caughtNames_.contains(dyn_cast<VarDecl>(dr->getDecl())))
      return "uses the caught exception '" + dr->getDecl()->getNameAsString() +
             "' other than in " + dr->getDecl()->getNameAsString() + ".what() (STN-175)";
    if (charsResultPtr(e))
      if (auto r = boundaryUse(e, "the pointer '" + sourceOf(e) + "' of a from_chars or to_chars result")) return r;
    // STN-170: inläsning (`std::cin >> n`, `std::getline(in, s)`) stöds inte;
    // skälet säger det i stället för att namnge AST-noden.
    // STN-171: inläsning bara som hel sats eller hela villkoret (där tar
    // exprStmt och condition hand om den, innan expr() nås).
    if (auto in = inputExpr(e))
      return "reads from " + in->stream + " inside an expression (STN-171: only as a statement or the whole condition)";
    if (inputFromStream(e))
      return std::string("reads from a stream other than std::cin, a std::istream& parameter or a local "
                         "std::ifstream or std::istringstream (STN-171)");
    // STN-170 del 1: medlemmar och `!f` på en lokal utström; alla andra
    // användningar av den underkänns här.
    {
      const Expr* object = nullptr;
      const CXXMethodDecl* md = nullptr;
      if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e->IgnoreParens())) {
        object = mc->getImplicitObjectArgument();
        md = mc->getMethodDecl();
      } else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e->IgnoreParens());
                 oc != nullptr && oc->getOperator() == OO_Exclaim && oc->getNumArgs() == 1) {
        object = oc->getArg(0);
        md = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
      }
      // STN-171: std::cin och en std::istream&-parameter: bara frågorna.
      if (object != nullptr && md != nullptr && localAnyStream(object).empty())
        if (std::string kind = inputStream(object); !kind.empty()) {
          std::string n = md->getNameAsString();
          std::optional<bool> changes = streamMember(*md, kind);
          if (!changes || (*changes && kind != "std::iostream&") || n == "is_open" || n == "close" || n == "str")
            return "calls '" + n + "' on input stream " + kind +
                   (kind == "std::iostream&" ? " (STN-171: only >>, <<, std::getline, flush, seekg, seekp, clear and "
                                               "the state queries)"
                                             : " (STN-171: only >>, std::getline and the state queries)");
          if (*changes && !effectHere)
            return "side effect inside expression: '" + n + "' changes input stream " + kind;
          if (n == "flush") callees_.emplace("output:" + kind, Callee{kind, "output " + kind, true, ""});
          else callees_.emplace("input:" + kind, Callee{kind, "input " + kind, true, ""});
          return std::nullopt;
        }
      if (object != nullptr && md != nullptr && streamRule(object))
        if (std::string kind = localAnyStream(object); !kind.empty()) {
          std::string name = cast<DeclRefExpr>(object->IgnoreParenImpCasts())->getDecl()->getNameAsString();
          std::optional<bool> changes = streamMember(*md, kind);
          bool out = !localStream(object).empty();
          if (!changes)
            return "calls '" + md->getNameAsString() + "' on " + (out ? "output" : "input") + " stream '" + name +
                   (out ? "' (STN-170: only <<, close, flush, is_open, the state queries and str)"
                        : "' (STN-171: only >>, std::getline, close, is_open and the state queries)");
          if (*changes && !effectHere)
            return "side effect inside expression: '" + md->getNameAsString() + "' changes " + (out ? "output" : "input") +
                   " stream '" + name + "'";
          if (*changes) markWrite(object);
          else markRead(object);
          return std::nullopt;
        }
      if (std::string kind = localStream(e); !kind.empty() && streamRule(e))
        return "uses output stream '" + cast<DeclRefExpr>(e->IgnoreParenImpCasts())->getDecl()->getNameAsString() +
               "' other than as the left operand of <<, the object of close, flush, is_open, a state query or "
               "str, or an argument for a std::ostream& parameter (STN-170)";
      if (std::string kind = localInStream(e); !kind.empty() && streamRule(e))
        return "uses input stream '" + cast<DeclRefExpr>(e->IgnoreParenImpCasts())->getDecl()->getNameAsString() +
               "' other than as the stream of >> or std::getline, or the object of close, is_open or a state "
               "query (STN-171)";
    }
    // Ett anrop genom en medlemspekare (`(o.*pm)()`) har ingen känd metod:
    // vilken kod som körs syns inte (G1).
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e); mc != nullptr && mc->getMethodDecl() == nullptr)
      return std::string("call through a pointer to member");
    // STN-107: o.~T() avslutar objektets livstid, och destruktorn körs igen
    // där objektet förstörs implicit.
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e); mc != nullptr && isa<CXXDestructorDecl>(mc->getMethodDecl()))
      return std::string("explicit destructor call (the destructor runs again where the object is destroyed)");
    if (lambdaArgs_.contains(e)) return std::nullopt;  // STN-79, se lambdaArguments
    // a lambda that captures only copies of values is itself a value
    // (returned, passed to a user function, kept in a local). Its body is
    // checked where it is called.
    if (const auto* le = dyn_cast<LambdaExpr>(e); le != nullptr && types_.valueClosure(*le->getLambdaClass())) {
      if (auto r = captures(*le)) return r;
      for (const Expr* init : le->capture_inits())
        if (init != nullptr)
          if (auto r = expr(init)) return r;
      return std::nullopt;
    }
    if (const Expr* value = oldValue(e)) return oldReason(value);  // SLV-51
    if (const auto* dr = dyn_cast<DeclRefExpr>(e)) {
      if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl()); vd != nullptr && lambdas_.contains(vd))
        return "lambda '" + vd->getNameAsString() + "' can only be called";
    }

    // a view argument that viewArguments has checked.
    if (viewArgs_.contains(e)) return std::nullopt;
    // Generellt skydd: varje uttryck måste ha värdetyp (eller void, för
    // anrop av void-funktioner). Fångar bl.a. pekare/referenser/klasser som
    // smyger in via uttryck vi annars skulle släppa igenom. (Uttryck har
    // aldrig referenstyp i clang; en referensparameter syns som ett lvalue
    // av typen T.)
    // vector<bool>: proxyn från v[i] släpps igenom här; den känns bara igen som
    // läsning (operator bool) eller skrivning (= bool), se VectorBool.hpp.
    if (const Expr* el = bitRead(e)) {
      markRead(el);
      return expr(el);
    }
    // STN-170: formatsträngen, också med konverteringen runt sig (fmt:s
    // fstring är ingen värdetyp, men konstanten lånar bara literalen).
    if (formatStringFromLiteral(withoutConversions(e))) return std::nullopt;
    // Ett glvalue av objekttyp (en port, *this, en parameter T&) får användas
    // som objekt eller referensargument; en kopia av det är en konstruktor och
    // underkänns där.
    // [rand.device]: a local std::random_device as the object of g(),
    // entropy(), min() or max(); nowhere else (std code it is passed to would
    // read the operating system unseen).
    if (randomDeviceObject(e)) return std::nullopt;
    // An ordinary string literal as an array (`larger(s, "Z")` binds it to
    // `const T&` with T = char[2]): static storage, never changed.
    if (const auto* lit = dyn_cast<StringLiteral>(e); lit != nullptr && lit->isOrdinary()) return std::nullopt;
    // [expr.typeid]: `typeid(x)` as the object of name() or hash_code()
    // (`typeid(x).name()`): an object with static storage owned by the
    // program's runtime. An operand
    // of polymorphic class type is evaluated and checked as an expression.
    if (const auto* ti = dyn_cast<CXXTypeidExpr>(e); ti != nullptr && typeInfoQuery(*ti)) {
      if (ti->isTypeOperand() || !ti->isPotentiallyEvaluated()) return std::nullopt;
      markRead(ti->getExprOperand());
      return expr(ti->getExprOperand());
    }
    // [template.valarray]: the result of an operator on whole valarrays
    // (std::_Expr in libstdc++) holds references to its operands. As an
    // operand inside the full expression it is read by std; a variable, a
    // parameter, a field or a result of its type is rejected where it is
    // declared, so it never outlives the operands.
    if (valarrayExpression(e->getType())) return std::nullopt;
    if (!e->getType()->isVoidType() && !types_.isValueType(e->getType()) && bitElement(e) == nullptr &&
        !returnsLambdaArgument(e) && !types_.polymorphicValue(e->getType()) && !rootConstructs_.contains(e) && !rootName(e) &&
        !(e->isGLValue() && !types_.whyNotObject(e->getType())) && !isLoanValueExpr(e) &&
        !isOwnedArrayName(e) &&
        !e->getType()->isNullPtrType()) {
      // STN-190: say why a std::future is not allowed (its result type).
      if (TypeRules::isFutureType(e->getType()))
        if (auto w = types_.whyNotValue(e->getType()); w && !w->empty())
          return "expression of type " + types_.typeName(e->getType()) + *w;
      return std::string("expression of type ") + types_.typeName(e->getType()) + " (" +
             e->getStmtClassName() + ")";
    }

    if (const auto* ce = dyn_cast<CXXConstructExpr>(e)) {
      if (auto r = polymorphicCopy(*ce)) return r;
      if (auto r = polymorphicOwnerConversion(*ce)) return r;
    }
    if (isa<IntegerLiteral, FloatingLiteral, CXXBoolLiteralExpr, CharacterLiteral,
            ImplicitValueInitExpr, CXXScalarValueInitExpr>(e))
      return std::nullopt;
    if (isa<CXXNullPtrLiteralExpr>(e)) return std::nullopt;  // nullptr (som pekare, se castExpr)
    // sizeof/alignof: en konstant; operanden utvärderas inte. Inte för VLA
    // (då är värdet inte konstant).
    if (const auto* u = dyn_cast<UnaryExprOrTypeTraitExpr>(e)) {
      bool sizeOrAlign = u->getKind() == UETT_SizeOf || u->getKind() == UETT_AlignOf ||
                         u->getKind() == UETT_PreferredAlignOf;
      if (sizeOrAlign && u->getIntegerConstantExpr(types_.context())) return std::nullopt;
      return std::string("unsupported expression: ") + e->getStmtClassName();
    }
    if (const auto* p = dyn_cast<ParenExpr>(e)) return pass(p->getSubExpr());
    // a != b i C++20 utan egen operator!=: clang skriver om till !(a == b)
    // (eller b == a). Den omskrivna formen är koden.
    if (const auto* rw = dyn_cast<CXXRewrittenBinaryOperator>(e)) return pass(rw->getSemanticForm());
    // STN-80: ett consteval-anrop (`x < 0` på std::strong_ordering bygger
    // std::__cmp_cat::__literal_zero) har körts av kompilatorn: resultatet är
    // en konstant, inget körs. Bara för ett prvalue av aritmetisk typ, enum
    // eller tom klass: en pekare eller ett fält kunde peka in i statisk lagring.
    if (const auto* c = dyn_cast<ConstantExpr>(e)) {
      if (c->isImmediateInvocation() && c->isPRValue() && constantValue(c->getType())) return std::nullopt;
      // STN-29: `std::format("n = {}", n)`. Formatsträngen är ett
      // consteval-anrop med literalen som enda argument; lånemodellen ser
      // literalens statiska lagring (formatStringFromLiteral).
      if (c->isImmediateInvocation() && formatStringFromLiteral(c)) return std::nullopt;
      return pass(c->getSubExpr());
    }
    // STN-65: mallparameter i en instans = det insatta värdet.
    if (const auto* t = dyn_cast<SubstNonTypeTemplateParmExpr>(e)) return pass(t->getReplacement());
    if (const auto* d = dyn_cast<CXXDefaultArgExpr>(e)) return expr(d->getExpr());
    // STN-71: en klamrad lista som blir en std::initializer_list. Elementen
    // granskas som argument; lånemodellen följer den temporära arrayen.
    if (const auto* il = dyn_cast<CXXStdInitializerListExpr>(e)) {
      const auto* array = dyn_cast<InitListExpr>(il->getSubExpr()->IgnoreImplicit());
      if (array == nullptr || !array->getType()->isConstantArrayType())
        return "unsupported initializer_list backing array";
      return args(array->inits());
    }
    if (const auto* d = dyn_cast<CXXDefaultInitExpr>(e)) {
      // STN-66: en standardinitierare är en del av konstruktionen, som en
      // initierare i konstruktorn (`std::span<const char> v{t};` lånar ett
      // annat fält: en kopia lånar originalet, STN-92).
      if (staticStringInit(d->getExpr(), d->getField()->getType())) return std::nullopt;
      if (auto r = expr(d->getExpr())) return r;
      if (usesThisExceptInitialized(d->getExpr(), *cast<CXXRecordDecl>(d->getField()->getParent()), earlierFields(*d->getField())))  // STN-104
        return "initializer of field '" + d->getField()->getNameAsString() + "' uses *this";
      return std::nullopt;
    }
    // Temporärer av värdetyp: destruktorn är trivial, implicit (medlemsvis)
    // eller del av en betrodd typ.
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) return pass(m->getSubExpr());
    if (const auto* w = dyn_cast<ExprWithCleanups>(e)) return pass(w->getSubExpr());
    if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) {  // STN-68: temporären förstörs
      if (const CXXDestructorDecl* d = b->getTemporary()->getDestructor())
        if (auto r = recordUserCode(*d)) return r;
      return pass(b->getSubExpr());
    }

    if (const auto* ice = dyn_cast<ImplicitCastExpr>(e)) return castExpr(ice, pass);
    if (isa<CStyleCastExpr, CXXStaticCastExpr, CXXFunctionalCastExpr>(e))
      return castExpr(llvm::cast<CastExpr>(e), [&](const Expr* sub) { return expr(sub); });
    if (const auto* dc = dyn_cast<CXXDynamicCastExpr>(e)) {
      if (auto r = dynamicCast(*dc)) return r;
      return expr(dc->getSubExpr());
    }

    if (const auto* dr = dyn_cast<DeclRefExpr>(e)) return declRef(dr);
    if (const auto* m = dyn_cast<MemberExpr>(e)) {
      // `it->first`, `it->second`, `(*it).second` on a flat_map
      // iterator: its operator* gives a pair of references into the key and
      // value containers, and operator-> a proxy holding that pair. The
      // member is the element, as `it->second` on a std::map iterator: the
      // dereference is checked as a call on the iterator.
      if (const CXXOperatorCallExpr* deref = flatMapElementAccess(*m)) {
        auto parts = callParts(deref);
        if (!parts) return parts.error();
        return callWith(*parts, effectHere);
      }
      // STN-97: ett fält i temporären från det yttersta anropet
      // (`m.emplace(k, v).second`) läses efter att anropet körts en gång.
      if (effectHere && !m->isArrow() && isa<FieldDecl>(m->getMemberDecl()) && isTemporary(m->getBase()))
        return pass(m->getBase());
      if (auto r = constPointerField(*m)) return r;  // STN-123
      return member(m);
    }
    if (const auto* subscript = dyn_cast<ArraySubscriptExpr>(e))
      if (const Expr* base = ownedArrayBase(*subscript)) return all(expr(base), expr(subscript->getIdx()));
    // A table that never changes, read by index: a const array of value
    // types at namespace scope built by the library's code (`names[i]` with
    // `const std::string names[] = {...};`), or a string literal
    // (`"CDHS"[i]`). Its size is known; that the index is inside it is
    // Silver's, as for every array.
    if (const auto* subscript = dyn_cast<ArraySubscriptExpr>(e))
      if (const Expr* table = constTableBase(*subscript)) {
        if (isa<StringLiteral>(table)) return expr(subscript->getIdx());
        return all(declRef(cast<DeclRefExpr>(table)), expr(subscript->getIdx()));
      }
    // STN-173: `data_[i]` i en vytyps S-medlem; indexet är inom vyn
    // (antagandet `view U S`, som S:s förvillkor).
    if (const auto* subscript = dyn_cast<ArraySubscriptExpr>(e);
        subscript != nullptr && viewFieldStep(subscript->getBase(), subscript->getIdx()))
      return all(expr(subscript->getBase()), expr(subscript->getIdx()));

    if (const auto* il = dyn_cast<InitListExpr>(e)) {
      // Ett godkänt arrayfält (tomt skäl) avslutar inte granskningen av
      // resten av listan (granskning 2026-12-04, L1).
      for (const Expr* init : il->inits()) {
        if (auto r = arrayFieldInit(il, init)) {
          if (*r) return *r;
          continue;
        }
        if (auto r2 = expr(init)) return r2;
      }
      return std::nullopt;
    }
    if (const auto* pl = dyn_cast<CXXParenListInitExpr>(e)) {
      for (const Expr* init : pl->getInitExprs())
        if (auto r = expr(init)) return r;
      return std::nullopt;
    }
    if (const auto* ce = dyn_cast<CXXConstructExpr>(e)) {
      const CXXConstructorDecl* ctor = ce->getConstructor();
      // STN-21: `return r.error();`, `std::string s = c.get();`: en
      // kopia (T(const T&)) av hela uttrycket är ingen del av ett större
      // uttryck. Anropet körs klart först, kopieringen läser bara resultatet.
      if (effectHere && ce->getNumArgs() == 1 && ctor->isCopyConstructor() &&
          ctor->getParamDecl(0)->getType()->getPointeeType().isConstQualified())
        effectGranted_.insert(ce->getArg(0));
      if (auto r = viewCopy(*ce)) return r;  // STN-123
      if (isUninitializedConstruct(ce))
        return "default-initialized " + recordName(*ctor->getParent()) +
               " (fields not initialized)";
      if (ctor->isTrivial() || isMemberwiseCopy(*ctor)) {
        // STN-72: en implicit/defaulted kopiering kör fältens egna
        // kopieringsfunktioner (och std::optional<T>(const optional&) T:s).
        if (!ctor->isTrivial())
          if (auto r = recordUserCode(*ctor)) return r;
        for (const Expr* a : ce->arguments()) markRead(a);
        return args(ce->arguments());
      }
      // STN-17: en implicit standardkonstruktor i en systemheader (std::array
      // av en egen typ) standardinitierar delarna; obestämda skalärer i dem
      // underkänns som i egen kod.
      if (ctor->isDefaultConstructor() && !ctor->isUserProvided() && !ce->requiresZeroInitialization() &&
          ctor->getASTContext().getSourceManager().isInSystemHeader(ctor->getLocation()))
        if (auto r = systemUninitialized(*ctor->getParent())) return r;
      // Implicit standardkonstruktor i egen kod: fältinitierarna granskas.
      // I en systemheader (std::vector<T>{}) är den betrodd som andra medlemmar.
      if (ctor->isDefaultConstructor() && !ctor->isUserProvided() &&
          !ctor->getASTContext().getSourceManager().isInSystemHeader(ctor->getLocation())) {
        // STN-66/67: den implicita konstruktorn kör fältens och basernas egna
        // konstruktorer (`Outer o;` med ett fält vars standardkonstruktor är egen).
        // recordUserCode granskar också standardargumenten som den
        // implicita konstruktorn ger fältens och basernas konstruktorer
        // (`Setting(unsigned = current_setting)`, STN-30).
        if (auto r = recordUserCode(*ctor)) return r;
        return defaultInit(*ctor->getParent(), ce->requiresZeroInitialization());  // LocalCheck 5: A()
      }
      return callWith(CallParts{ctor, nullptr, false, Mode::value, argList(ce->arguments()), ce},
                      effectHere);
    }

    if (const auto* u = dyn_cast<UnaryOperator>(e)) {
      switch (u->getOpcode()) {
        case UO_Plus: case UO_Minus: case UO_Not: case UO_LNot:
          return expr(u->getSubExpr());
        case UO_Deref:
          if (isa<CXXThisExpr>(stripNoOp(u->getSubExpr()))) return std::nullopt;  // *this
          // *p för en pekare (ett lånevärde): lånemodellen följer vad p pekar på.
          if (types_.isLoanValue(u->getSubExpr()->getType())) return expr(u->getSubExpr());
          return "unsupported unary operator: *";
        case UO_AddrOf:
          // STN-17: adressen till en lokal utan initierare innan den säkert är tilldelad.
          if (addressBeforeAssigned_.contains(u))
            if (const auto* dr = dyn_cast<DeclRefExpr>(u->getSubExpr()->IgnoreParens()))
              if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl()); vd != nullptr && unassigned_.contains(vd))
                return "takes the address of local variable '" + vd->getNameAsString() +
                       "' without initializer before it is assigned";
          // &x: ett lån av x (lånemodellen). Inte av en temporär eller funktion.
          if (u->getSubExpr()->isGLValue() && types_.isLoanValue(u->getType())) return expr(u->getSubExpr());
          return "unsupported unary operator: &";
        case UO_PreInc: case UO_PreDec: case UO_PostInc: case UO_PostDec:
          return innerSideEffect(u, u->getSubExpr(), nullptr, UnaryOperator::getOpcodeStr(u->getOpcode()).str());
        default:
          return std::string("unsupported unary operator: ") +
                 UnaryOperator::getOpcodeStr(u->getOpcode()).str();
      }
    }
    if (const auto* b = dyn_cast<BinaryOperator>(e)) {
      if (b->isPtrMemOp()) return "unsupported binary operator: pointer-to-member";
      if (b->isAssignmentOp())  // =, +=, -= osv.: som sats (exprStmt), eller STN-20 andra stycket
        return innerSideEffect(b, b->getLHS(), b->getRHS(), b->getOpcodeStr().str());
      // STN-18/20: komma bara som kedja av satser (exprStmt), inte i ett uttryck.
      // Operanderna först: deras skäl (en sidoeffekt) säger mer.
      if (b->getOpcode() == BO_Comma) {
        if (auto r = all(expr(b->getLHS()), expr(b->getRHS()))) return r;
        return std::string("comma operator inside an expression");
      }
      // STN-39, del c: `r.ptr - x.data()`, antalet tecken
      // som lästes. Att båda pekar in i samma objekt kräver lånemodellen (STN-136).
      if (b->getOpcode() == BO_Sub && b->getLHS()->getType()->isPointerType() &&
          b->getRHS()->getType()->isPointerType()) {
        auto boundary = [&](const Expr* x) {
          x = x->IgnoreParenImpCasts();
          const auto* xb = dyn_cast<BinaryOperator>(x);
          return charsResultPtr(x) || (xb != nullptr && endPointer(*xb));
        };
        if (boundary(b->getLHS()) || boundary(b->getRHS())) return all(expr(b->getLHS()), expr(b->getRHS()));
      }
      // STN-39: slutpekaren x.data() + x.size().
      if (endPointer(*b)) {
        if (auto r = boundaryUse(b, "the end pointer '" + sourceOf(b) + "'")) return r;
        return all(expr(b->getLHS()), expr(b->getRHS()));
      }
      // Pekare: bara == och != (nullptr eller samma objekt). Aritmetik och
      // ordning (<, >) är inte lån utan adresser.
      if ((b->getLHS()->getType()->isPointerType() || b->getRHS()->getType()->isPointerType()) &&
          !b->isEqualityOp() && !positions_.steps.contains(b) &&
          !(b->isAdditiveOp() && b->getType()->isPointerType() &&
            iteratorStep(b->getLHS()->getType()->isPointerType() ? b->getLHS() : b->getRHS(),
                         b->getLHS()->getType()->isPointerType() ? b->getRHS() : b->getLHS()))) {
        if (b->isAdditiveOp() && b->getType()->isPointerType() &&
            array_positions::intoArray(b, types_.context()))
          return "pointer arithmetic or ordering: " + b->getOpcodeStr().str() + kArrayFormsHint;
        return "pointer arithmetic or ordering: " + b->getOpcodeStr().str();
      }
      // STN-106: `this != &o`, vakten i en godkänd flyttilldelning (formen
      // prövades med klassens typ). Annars är this inget uttryck i Stone.
      if (types_.owning().sanctioned(b))
        return expr(isa<CXXThisExpr>(b->getLHS()->IgnoreParenImpCasts()) ? b->getRHS() : b->getLHS());
      // STN-74: `it != v.end()` där iteratorn är en pekare (std::array): som
      // jämförelsen av iteratorklasser läser den bara v.
      if (b->isEqualityOp() && b->getLHS()->getType()->isPointerType() && b->getRHS()->getType()->isPointerType())
        for (const Expr* side : {b->getLHS(), b->getRHS()})
          if (const Expr* call = iteratorSource(side)) readCalls_.insert(call);
      return all(expr(b->getLHS()), expr(b->getRHS()));
    }
    if (const auto* co = dyn_cast<ConditionalOperator>(e))
      return all(expr(co->getCond()), expr(co->getTrueExpr()), expr(co->getFalseExpr()));

    if (preCondition(e) != nullptr) return "PORK_PRE must come before all other statements";
    if (postCondition(e) != nullptr) return "PORK_POST must come before all other statements";
    if (unchangedValue(e) != nullptr) return "PORK_UNCHANGED must come before all other statements";
    if (flowRequirement(e) != nullptr) return "PORK_DEPENDS must come before all other statements";
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e); oc != nullptr && oc->getOperator() == OO_Call) {
      if (const VarDecl* f = lambdaVar(oc->getArg(0))) {
        const auto* op = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
        if (op == nullptr) return "indirect lambda call";
        std::vector<const Expr*> rest = argList(oc->arguments());
        rest.erase(rest.begin());
        return lambdaCall(*op, *lambdas_.at(f), rest, effectHere, "lambda '" + f->getNameAsString() + "'");
      }
      // a call through an object of value closure type (a parameter
      // of a function template, a returned lambda kept in a local): the body
      // as for a local lambda; the object is read.
      if (const CXXRecordDecl* rd = oc->getArg(0)->getType().getNonReferenceType()->getAsCXXRecordDecl();
          rd != nullptr && rd->isLambda() && immediateLambda(oc->getArg(0)) == nullptr &&
          (types_.valueClosure(*rd) || types_.borrowingClosure(*rd))) {
        const auto* op = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
        if (op == nullptr) return "indirect lambda call";
        markRead(oc->getArg(0));
        if (types_.valueClosure(*rd)) {
          if (auto r = expr(oc->getArg(0))) return r;
        } else if (const auto* dr = dyn_cast<DeclRefExpr>(oc->getArg(0)->IgnoreParenImpCasts());
                   dr == nullptr || !isa<ParmVarDecl>(dr->getDecl())) {
          return std::string("call of a lambda that captures by reference, other than through a parameter");
        }
        const LambdaBody& body = lambdaBody(*op);
        if (body.reason) return "in the lambda: " + *body.reason;
        std::vector<const Expr*> rest = argList(oc->arguments());
        rest.erase(rest.begin());
        std::vector<Use> uses;
        for (unsigned i = 0; i < rest.size(); ++i) uses.push_back({rest[i], paramMode(*op, i)});
        for (const Use& u : uses) {
          if (u.mode == Mode::mutRef) markWrite(u.e);
          else markRead(u.e);
        }
        if (auto r = args(rest)) return r;
        return checkUses(uses, effectHere, "the lambda");
      }
      // STN-147: en lambda som anropas där den skapas (`[&v] { ... }()`):
      // fångsterna som för en lokal lambda, anropet som ett anrop av den.
      if (const LambdaExpr* le = immediateLambda(oc->getArg(0))) {
        const auto* op = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
        if (op == nullptr) return "indirect lambda call";
        if (auto r = captures(*le)) return r;
        std::vector<const Expr*> rest = argList(oc->arguments());
        rest.erase(rest.begin());
        return lambdaCall(*op, *le, rest, effectHere, "the immediately invoked lambda");
      }
    }
    if (const auto* c = dyn_cast<CallExpr>(e); c != nullptr && e->getStmtClass() == Stmt::CallExprClass &&
                                                c->getDirectCallee() != nullptr &&
                                                c->getDirectCallee()->getQualifiedNameAsString() == "std::visit")
      return visit(*c, effectHere);
    if (const Expr* a = moveArg(e)) return movedFrom(e, a);
    // STN-190: get() empties a std::future (valid() is false after it, and
    // another get() is undefined, [futures.unique.future]/3): like
    // std::move(f), f shall not be used after it until it is assigned again.
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e);
        mc != nullptr && mc->getMethodDecl() != nullptr && mc->getMethodDecl()->getNameAsString() == "get" &&
        TypeRules::isFutureType(mc->getImplicitObjectArgument()->getType()))
      if (std::optional<Path> p = pathOf(mc->getImplicitObjectArgument())) {
        std::string moved = "std::move(" + p->text + ")";
        if (auto r = movedFrom(e, mc->getImplicitObjectArgument())) {
          std::string s = *r;
          for (std::size_t at; (at = s.find(moved)) != std::string::npos;) s.replace(at, moved.size(), p->text + ".get()");
          for (std::size_t at; (at = s.find("std::move")) != std::string::npos;) s.replace(at, 9, "get()");
          return s + " (STN-190)";
        }
      }
    // a user-defined literal (`"abc"s`, `10ms`, `1.5_km`) is a call of
    // its literal operator, checked as one.
    if (isa<CXXMemberCallExpr, CXXOperatorCallExpr, UserDefinedLiteral>(e) ||
        e->getStmtClass() == Stmt::CallExprClass) {
      // Medlemsvis tilldelning (a = b för structar) är en sidoeffekt: bara
      // tillåten som egen sats (se exprStmt).
      if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e); oc != nullptr && isMemberwiseAssign(oc))
        return "side effect inside expression: =";
      if (auto r = caughtWhat(e)) return *r;  // STN-175
      if (const auto* mc = dyn_cast<CallExpr>(e); mc != nullptr && byteFunction(*mc))
        return mc->getDirectCallee()->getName().str() +
               " other than as a whole expression statement (STN-17, " + mc->getDirectCallee()->getName().str() +
               " of a whole object)";
      // STN-39: std::bit_cast<To>(from) bara där varje bitmönster är ett värde.
      if (const auto* bc = dyn_cast<CallExpr>(e); bc != nullptr && bc->getNumArgs() == 1 &&
                                                  bc->getDirectCallee() != nullptr &&
                                                  bc->getDirectCallee()->getQualifiedNameAsString() == "std::bit_cast" &&
                                                  inSystemHeader(*bc->getDirectCallee()))
        if (auto r = punTypes(bc->getType(), bc->getArg(0)->getType(), "std::bit_cast")) return r;
      if (auto r = viewArguments(e)) return r;
      auto parts = callParts(e);
      if (!parts) return parts.error();
      return callWith(*parts, effectHere);
    }

    // STN-106: new och delete bara där ett ägande fält tar och släpper sitt
    // objekt (formen prövades med klassens typ). T:s konstruktor och
    // destruktor körs; operator new/delete är anrop som andra.
    if (const auto* n = dyn_cast<CXXNewExpr>(e)) {
      if (!types_.owning().sanctioned(n)) return std::string("new-expression outside the initializer of an owning field (STN-106)");
      if (n->getInitializer() == nullptr)
        return "new " + types_.typeName(n->getAllocatedType()) + " without an initializer (fields not initialized)";
      if (auto r = recordCallee(*n->getOperatorNew())) return r;
      if (const FunctionDecl* d = n->getOperatorDelete())
        if (auto r = recordCallee(*d)) return r;
      return expr(n->getInitializer());
    }
    if (const auto* d = dyn_cast<CXXDeleteExpr>(e)) {
      if (!types_.owning().sanctioned(d)) return std::string("delete-expression outside the destructor of an owning field (STN-106)");
      if (auto r = recordCallee(*d->getOperatorDelete())) return r;
      if (auto r = destroyed(d->getDestroyedType())) return r;
      return expr(d->getArgument());
    }

    return std::string("unsupported expression: ") + e->getStmtClassName();
  }

  // Standardinitiering via implicit konstruktor: varje fält har en
  // initierare (granskas som rent uttryck), är en klass med egen sådan
  // initiering, eller en betrodd typ (systemheader).
  // Använder uttrycket *this (fält, metoder, this), även via standardinitierare
  // och standardargument?
  static bool usesThis(const Stmt* s) {
    if (s == nullptr) return false;
    if (isa<CXXThisExpr>(s)) return true;
    if (const auto* d = dyn_cast<CXXDefaultInitExpr>(s)) return usesThis(d->getExpr());
    if (const auto* d = dyn_cast<CXXDefaultArgExpr>(s)) return usesThis(d->getExpr());
    for (const Stmt* c : s->children())
      if (usesThis(c)) return true;
    return false;
  }

  // STN-104: fälten i samma klass som deklareras före f, och därmed
  // initieras före f ([class.base.init]: i deklarationsordning).
  static std::set<const FieldDecl*> earlierFields(const FieldDecl& f) {
    std::set<const FieldDecl*> out;
    for (const FieldDecl* g : f.getParent()->fields()) {
      if (g == &f) break;
      out.insert(g);
    }
    return out;
  }

  // STN-66 (c): som usesThis, men läsning av ett aritmetiskt fält eller
  // enumfält i klassen `rd` som redan är initierat (`initialized`), via
  // implicit this (`y(x + 1)`), räknas inte: det är en kopia av ett värde.
  static bool usesThisExceptInitialized(const Stmt* s, const CXXRecordDecl& rd,
                                        const std::set<const FieldDecl*>& initialized) {
    if (s == nullptr) return false;
    if (const auto* c = dyn_cast<ImplicitCastExpr>(s); c != nullptr && c->getCastKind() == CK_LValueToRValue)
      if (const auto* m = dyn_cast<MemberExpr>(c->getSubExpr()->IgnoreParens()))
        if (const auto* t = dyn_cast<CXXThisExpr>(m->getBase()); t != nullptr && t->isImplicit())
          if (const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
              f != nullptr && f->getParent() == &rd && initialized.contains(f) &&
              (f->getType()->isArithmeticType() || f->getType()->isEnumeralType()))
            return false;
    if (isa<CXXThisExpr>(s)) return true;
    if (const auto* d = dyn_cast<CXXDefaultInitExpr>(s)) return usesThis(d->getExpr());
    if (const auto* d = dyn_cast<CXXDefaultArgExpr>(s)) return usesThis(d->getExpr());
    for (const Stmt* c : s->children())
      if (usesThisExceptInitialized(c, rd, initialized)) return true;
    return false;
  }

  // Bas- eller delegerande initierare: anropet till konstruktorn (STN-66).
  // Inte via expr(): uttrycket har basens typ, som kan vara en objekttyp.
  Reason constructorCall(const CXXConstructExpr& ce) {
    const CXXConstructorDecl* ctor = ce.getConstructor();
    if (auto r = viewCopy(ce)) return r;  // STN-123
    if (ctor->isTrivial()) return args(ce.arguments());
    if (ctor->isDefaultConstructor() && !ctor->isUserProvided() &&
        !ctor->getASTContext().getSourceManager().isInSystemHeader(ctor->getLocation())) {
      if (auto r = recordUserCode(*ctor)) return r;  // STN-66/67, som ovan
      return defaultInit(*ctor->getParent(), ce.requiresZeroInitialization());  // LocalCheck 5: A()
    }
    return callWith(CallParts{ctor, nullptr, false, Mode::value, argList(ce.arguments()), &ce}, true);
  }

  // STN-17: lämnar standardinitiering av en typ från en systemheader något
  // obestämt? Inte med en egen standardkonstruktor (betrodd std-kod: vector,
  // string, pair). Ett aggregat (std::array, std::div_t, std::timespec)
  // granskas del för del: en standardinitierare räknas, en egen typ som del
  // granskas som egen kod (defaultInit), en skalär utan initierare är obestämd.
  Reason systemUninitialized(const CXXRecordDecl& rd) {
    for (const CXXConstructorDecl* ctor : rd.ctors())
      if (ctor->isDefaultConstructor() && ctor->isUserProvided()) return std::nullopt;
    std::string name = types_.typeName(rd.getASTContext().getCanonicalTagType(&rd));
    if (rd.isUnion()) return "default-initialized " + name + " (a union)";
    for (const CXXBaseSpecifier& b : rd.bases()) {
      const CXXRecordDecl* brd = b.getType()->getAsCXXRecordDecl();
      if (brd == nullptr) return "default-initialized " + name + " (fields not initialized)";
      if (auto r = partUninitialized(*brd)) return r;
    }
    for (const FieldDecl* f : rd.fields()) {
      if (f->hasInClassInitializer()) continue;
      const CXXRecordDecl* frd = f->getType()->getBaseElementTypeUnsafe()->getAsCXXRecordDecl();
      if (frd == nullptr || f->getType()->isReferenceType())
        return "default-initialized " + name + " (fields not initialized)";
      if (auto r = partUninitialized(*frd)) return r;
    }
    return std::nullopt;
  }

  Reason partUninitialized(const CXXRecordDecl& part) {
    if (!part.hasDefinition()) return "default-initialized " + recordName(part) + " (no definition)";
    const CXXRecordDecl& d = *part.getDefinition();
    if (d.getASTContext().getSourceManager().isInSystemHeader(d.getLocation())) return systemUninitialized(d);
    for (const CXXConstructorDecl* ctor : d.ctors())
      if (ctor->isDefaultConstructor() && ctor->isUserProvided()) return std::nullopt;  // granskas i sin kropp
    if (d.hasTrivialDefaultConstructor()) {
      if (!hasFields(d.getASTContext().getCanonicalTagType(&d))) return std::nullopt;
      return "default-initialized " + recordName(d) + " (fields not initialized)";
    }
    return defaultInit(d);
  }

  // En implicit standardkonstruktor: varje delobjekt (baser och fält, F1 i
  // den adversariella granskningen) ska få ett värde.
  // `zeroed`: objektet värdeinitieras ([dcl.init.general]: nollställs före den
  // implicita konstruktorn), så ett fält utan initierare har ett värde.
  Reason defaultInit(const CXXRecordDecl& rd, bool zeroed = false) {
    for (const Subobject& o : subobjects(rd)) {
      std::string what = o.field != nullptr ? "field '" + o.field->getNameAsString() + "'"
                                             : "base " + types_.typeName(o.type());
      if (o.field != nullptr && o.field->hasInClassInitializer()) {
        const Expr* init = o.field->getInClassInitializer();
        if (types_.isOwnedArray(o.field->getType())) {
          if (usesThis(init)) return "initializer of " + what + " uses *this";
          if (auto r = arrayElements(init)) return r;
        } else if (staticStringInit(init, o.field->getType())) {
          continue;
        } else if (auto r = expr(init)) {
          return r;
        }
        if (usesThisExceptInitialized(init, rd, earlierFields(*o.field)))  // STN-104
          return "initializer of " + what + " uses *this";
        continue;
      }
      // STN-75: ett arrayfält utan initierare initieras element för element,
      // som ett fält av elementtypen.
      const CXXRecordDecl* sub = o.type()->getBaseElementTypeUnsafe()->getAsCXXRecordDecl();
      if (sub != nullptr && sub->getASTContext().getSourceManager().isInSystemHeader(sub->getLocation())) {
        // En std-typ initierar sig själv bara med en egen standardkonstruktor
        // (vector, string, pair). Aggregat (std::array, std::div_t) granskas
        // genom sina delar.
        if (!zeroed && partUninitialized(*sub)) return what + " of " + recordName(rd) + " is not initialized";
        continue;
      }
      if (sub != nullptr && sub->hasDefinition() && !sub->hasTrivialDefaultConstructor()) {
        // LocalCheck 4 (granskning 2026-12-04): en egen standardkonstruktor
        // granskas i sin kropp (STN-66), anropet registreras (recordUserCode).
        bool own = std::ranges::any_of(sub->getDefinition()->ctors(), [](const CXXConstructorDecl* c) {
          return c->isDefaultConstructor() && c->isUserProvided();
        });
        if (!own)
          if (auto r = defaultInit(*sub->getDefinition(), zeroed)) return r;
        continue;
      }
      if (sub != nullptr && !hasFields(o.type())) continue;  // tom: inget att initiera
      if (zeroed) continue;
      return what + " of " + recordName(rd) + " is not initialized";
    }
    return std::nullopt;
  }

  template <typename Range>
  static std::vector<const Expr*> argList(Range range) {
    std::vector<const Expr*> out;
    for (const Expr* a : range) out.push_back(a);
    return out;
  }

  template <typename Range>
  Reason args(Range range) {
    for (const Expr* arg : range)
      if (auto r = expr(arg)) return r;
    return std::nullopt;
  }

  // Objektets läge i ett metodanrop. En icke-const metod i en systemheader
  // som summaries/std.txt säger bara läser (reads/access), och vars resultat
  // bara läses, räknas som const: `*o + 1`, `v[i].x` där `o`/`v` inte är const
  // (STN-37). Inte för att det finns en const-överlagring: det vore en gissning.
  Mode objectMode(const CXXMethodDecl& md, const Expr* call) const {
    if (md.isConst()) return Mode::constRef;
    return readCalls_.contains(call) ? Mode::constRef : Mode::mutRef;
  }

  // Accessor: anrop till en instansmetod i en systemheader som är const eller
  // som std.txt säger bara läser, och returnerar en referens eller (operator->) en pekare
  // in i objektet: v[i], v.at(i), *o, o.value(), o->. Objektet, annars nullptr.
  const Expr* accessorObject(const Expr* e) const {
    e = stripNoOp(e);
    const CXXMethodDecl* md = nullptr;
    const Expr* object = nullptr;
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e)) {
      md = mc->getMethodDecl();
      object = mc->getImplicitObjectArgument();
    } else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e)) {
      md = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
      if (md != nullptr && oc->getNumArgs() > 0) object = oc->getArg(0);
    } else if (const auto* fc = dyn_cast<CallExpr>(e); fc != nullptr && fc->getNumArgs() == 1) {
      // std::get<I>(t) ([tuple.elem], [variant.get]): ett fritt std-anrop som
      // ger T& in i sitt enda argument, med access i std.txt, som t.first.
      const FunctionDecl* fd = fc->getDirectCallee();
      if (fd == nullptr || isa<CXXMethodDecl>(fd) || !fd->getReturnType()->isLValueReferenceType()) return nullptr;
      if (!fd->getASTContext().getSourceManager().isInSystemHeader(fd->getLocation())) return nullptr;
      if (!fc->getArg(0)->isLValue() || !types_.libraryReads(*fd)) return nullptr;
      return fc->getArg(0);
    }
    if (md == nullptr || !md->isInstance() || object == nullptr) return nullptr;
    QualType rt = md->getReturnType();
    if (!rt->isLValueReferenceType() && !(md->getOverloadedOperator() == OO_Arrow && rt->isPointerType()) &&
        !isVectorBoolProxyAccessor(*md))  // v[i] på vector<bool>: proxyn räknas som elementet
      return nullptr;
    if (!md->getASTContext().getSourceManager().isInSystemHeader(md->getLocation())) return nullptr;
    if (!md->isConst() && !types_.libraryReads(*md)) return nullptr;
    return sharedOwnerObject(object);
  }

  // Text för en accessor-väg i meddelanden: "v[...]", "*o", "o.value()".
  static std::string exprText(const Expr* e, const std::string& object) {
    e = stripNoOp(e);
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e)) {
      if (oc->getOperator() == OO_Subscript) return object + "[...]";
      if (oc->getOperator() == OO_Star) return "*" + object;
    }
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e))
      return object + "." + mc->getMethodDecl()->getNameAsString() + "(...)";
    if (const auto* fc = dyn_cast<CallExpr>(e); fc != nullptr && fc->getDirectCallee() != nullptr)
      return fc->getDirectCallee()->getQualifiedNameAsString() + "(" + object + ")";
    return object;
  }

  // `*it`/`it->` (iteratorklass eller pekare) där it är ett anrop som
  // iteratorSource godtar: anropet, annars nullptr.
  const Expr* dereferencedIteratorSource(const Expr* e) const {
    const Expr* operand = nullptr;
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e);
        oc != nullptr && (oc->getOperator() == OO_Star || oc->getOperator() == OO_Arrow) && oc->getNumArgs() == 1 &&
        oc->getDirectCallee() != nullptr && inSystemHeader(*oc->getDirectCallee()))
      operand = oc->getArg(0);
    else if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_Deref)
      operand = u->getSubExpr();
    if (operand == nullptr) return nullptr;
    const Expr* source = iteratorSource(operand);
    return source != nullptr && isa<CXXMemberCallExpr>(source) ? source : nullptr;
  }

  // Roten i a.b[i].c / o->f / *o: accessor-anropet, eller nullptr.
  const Expr* accessorRoot(const Expr* e) const {
    while (true) {
      e = stripNoOp(e);
      // `*c.begin()`, `c.find(k)->second`: avreferering av en iterator direkt
      // ur ett icke-const std-anrop som std.txt säger bara läser (access).
      // Anropet ändrar inte c; att iteratorn är giltig avgör lånemodellen.
      if (const Expr* source = dereferencedIteratorSource(e)) return source;
      if (accessorObject(e) != nullptr) return e;
      // `it->second` on a flat_map iterator: its operator-> or
      // operator*, as on a std::map iterator.
      if (const auto* m = dyn_cast<MemberExpr>(e))
        if (const CXXOperatorCallExpr* deref = flatMapElementAccess(*m)) {
          if (const Expr* source = dereferencedIteratorSource(deref)) return source;
          return deref;
        }
      if (const auto* m = dyn_cast<MemberExpr>(e)) {
        e = m->getBase();
        continue;
      }
      // STN-2: a base is part of the object; a method of a base class
      // called through `o->` or `*o` reaches the same accessor.
      if (const auto* c = dyn_cast<ImplicitCastExpr>(e);
          c != nullptr && (c->getCastKind() == CK_UncheckedDerivedToBase || c->getCastKind() == CK_DerivedToBase)) {
        e = c->getSubExpr();
        continue;
      }
      // STN-75: v[k].data[i] är en del av elementet v[k], som v[k].n.
      if (const auto* s = dyn_cast<ArraySubscriptExpr>(e))
        if (const Expr* base = ownedArrayBase(*s)) {
          e = base;
          continue;
        }
      if (const auto* c = dyn_cast<ImplicitCastExpr>(e); c != nullptr && c->getCastKind() == CK_LValueToRValue) {
        e = c->getSubExpr();
        continue;
      }
      return nullptr;
    }
  }

  // `e` läses (lvalue -> rvalue, kopia, const&-argument): ett accessor-anrop
  // i roten räknas som const (se objectMode).
  void markRead(const Expr* e) {
    if (const Expr* root = accessorRoot(e)) readCalls_.insert(stripNoOp(root));
  }

  // `e` skrivs (tilldelning, ++, T&-argument). Ett accessor-anrop i roten är
  // en skrivning till behållaren; den spåras som en väg (pathOf), så själva
  // anropet räknas inte som en egen sidoeffekt.
  void markWrite(const Expr* e) { markRead(e); }

  static bool removesConst(const CastExpr& c) {
    QualType from = c.getSubExpr()->getType(), to = c.getType();
    if (c.getSubExpr()->isGLValue() && c.isGLValue())  // (int&)x: objektets egen typ
      return from.isConstQualified() && !to.isConstQualified();
    for (int depth = 0; depth < 4; ++depth) {
      const auto* fp = from->getAs<PointerType>();
      const auto* tp = to->getAs<PointerType>();
      if (fp == nullptr || tp == nullptr) return false;
      from = fp->getPointeeType();
      to = tp->getPointeeType();
      if (from.isConstQualified() && !to.isConstQualified()) return true;
    }
    return false;
  }

  // dynamic_cast<T*>(p) gives null when the dynamic type does not fit
  // (null is a value, followed by STN-89), and the result borrows p's object;
  // dynamic_cast<T&>(r) throws std::bad_cast then, an assumption Silver
  // proves (SLV-43), like a throw. [class.cdtor]/6: in a constructor or
  // destructor of C, the object under construction may be the operand, and
  // an operand whose static type is not C or a base of C is undefined.
  Reason dynamicCast(const CXXDynamicCastExpr& dc) {
    QualType to = dc.getTypeAsWritten();  // dynamic_cast<void*>: no loan value, rejected as such
    const ASTContext& ctx = types_.context();
    const FunctionDecl* fn = nullptr;
    DynTypedNodeList parents = const_cast<ASTContext&>(ctx).getParents(dc);
    for (int guard = 0; !parents.empty() && guard < 256 && fn == nullptr; ++guard) {
      if (const auto* f = parents[0].get<FunctionDecl>()) fn = f;
      else if (const auto* l = parents[0].get<LambdaExpr>()) fn = l->getCallOperator();
      else parents = const_cast<ASTContext&>(ctx).getParents(parents[0]);
    }
    if (isa_and_nonnull<CXXConstructorDecl, CXXDestructorDecl>(fn)) {
      const CXXRecordDecl* cls = cast<CXXMethodDecl>(fn)->getParent();
      QualType from = dc.getSubExpr()->getType();
      if (from->isPointerType()) from = from->getPointeeType();
      const CXXRecordDecl* op = from->getAsCXXRecordDecl();
      if (op == nullptr || cls == nullptr ||
          (op->getCanonicalDecl() != cls->getCanonicalDecl() && !cls->isDerivedFrom(op)))
        return "dynamic_cast in a constructor or destructor of " + cls->getNameAsString() +
               " of an operand of type " + types_.typeName(from.getUnqualifiedType()) +
               ", which is not that class or a base: undefined while the object is constructed or destroyed "
               "([class.cdtor]/6)";
    }
    if (to->isReferenceType())
      callees_.emplace("throws:std::bad_cast", Callee{"std::bad_cast", "throws std::bad_cast", true, ""});
    return std::nullopt;
  }

  template <typename Pass>
  Reason castExpr(const CastExpr* c, Pass pass) {
    // STN-163: en explicit kast till T&& flyttar utan STN-57-kontrollerna
    // (bara std::move känns igen, moveArg). Granskning 2026-12-04, L2.
    // Kompilatorns egna kast i en defaulted flytt (clang CastForMoving) har en
    // punkt som källintervall (en skriven static_cast<T&&>(x) sträcker sig över
    // uttrycket); de är memberwise-flytten (STN-72), inte koden.
    const auto* named = dyn_cast<CXXNamedCastExpr>(c);
    bool written = named == nullptr || named->getBeginLoc() != named->getEndLoc();
    if (isa<ExplicitCastExpr>(c) && c->isXValue() && written)
      return std::string("cast to an rvalue reference (use std::move, STN-57)");
    if (c->getCastKind() == CK_LValueToRValue) markRead(c->getSubExpr());
    // LocalCheck 9 (granskning 2026-12-04): en explicit kast som tar bort
    // const (`(int&)x`, `const_cast`, `(T*)p` på en const-pekare) står inte
    // på tillåtelselistan; den stoppades bara av lånemodellen.
    if (isa<ExplicitCastExpr>(c) && removesConst(*c)) return std::string("cast removes const");
    switch (c->getCastKind()) {
      case CK_LValueToRValue: case CK_NoOp:
      case CK_IntegralCast: case CK_IntegralToBoolean: case CK_IntegralToFloating:
      case CK_FloatingToIntegral: case CK_FloatingToBoolean: case CK_FloatingCast:
      case CK_BooleanToSignedIntegral:
      case CK_PointerToBoolean: case CK_NullToPointer:  // if (p), p == nullptr
      case CK_ToVoid:  // inuti ett uttryck: operanden granskas som vanligt
      // Implicit konvertering via konstruktor/konverteringsfunktion: själva
      // anropet ligger under och granskas som ett anrop.
      case CK_ConstructorConversion: case CK_UserDefinedConversion:
      // STN-2: en icke-virtuell bas är en del av objektet (vägen: pathOf).
      case CK_UncheckedDerivedToBase: case CK_DerivedToBase:
        return pass(c->getSubExpr());
      case CK_ArrayToPointerDecay:
        // an ordinary string literal as `const char*`: static storage,
        // terminated, read-only. What may be done with the pointer is
        // decided where it is used (cStringSource for output).
        if (literalDecay(*c)) return std::nullopt;
        // STN-29: a literal choice whose branches have the same array
        // type (`b ? "a" : "b"`) decays as a whole; its branches are such
        // text, and only its conditions run code.
        if (literalChoiceDecay(*c)) return choiceConditions(c->getSubExpr());
        if (positions_.decays.contains(c)) return pass(c->getSubExpr());  // STN-191
        if (types_.context().getAsConstantArrayType(c->getSubExpr()->getType()))
          return std::string("unsupported cast: ") + c->getCastKindName() + kArrayFormsHint;
        return std::string("unsupported cast: ") + c->getCastKindName();
      default:
        return std::string("unsupported cast: ") + c->getCastKindName();
    }
  }

  // Ett värde utan adresser: inga referenser eller pekare, inte heller i fält,
  // baser eller element. En konstant som håller en adress ändras aldrig själv,
  // men det den pekar på kan vara en föränderlig global (STN-22).
  static bool holdsNoAddress(QualType t) {
    t = t.getCanonicalType();
    if (t->isReferenceType() || t->isAnyPointerType() || t->isMemberPointerType()) return false;
    if (const auto* at = dyn_cast<ArrayType>(t.getTypePtr())) return holdsNoAddress(at->getElementType());
    const auto* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr) return true;
    if (!rd->hasDefinition()) return false;
    rd = rd->getDefinition();
    for (const CXXBaseSpecifier& b : rd->bases())
      if (!holdsNoAddress(b.getType())) return false;
    for (const FieldDecl* f : rd->fields())
      if (!holdsNoAddress(f->getType())) return false;
    return true;
  }

  // STN-172: startvärdet för ett `const char*`-fält (medlems-
  // initierare eller standardvärde) får vara en strängliteral, eller en
  // `constexpr const char* const` som är en literal eller nullptr. Pekaren
  // lånar statiskt minne som aldrig ändras; inget annat sammanhang.
  static bool staticStringInit(const Expr* e, QualType field) {
    if (stringLiteralArg(e, field) != nullptr) return true;
    if (!isConstCharPointer(field)) return false;
    const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
    const auto* vd = dr == nullptr ? nullptr : dyn_cast<VarDecl>(dr->getDecl());
    return vd != nullptr && staticStringConstant(*vd);
  }

  // A const variable of a value type (std::string, std::vector, std::map,
  // ...) with static storage whose initializer runs code, but only the
  // library's (constructors, literals; no function of the program's own):
  // `const std::string whitespace = " \t";`. It never changes. At namespace
  // scope it is initialized before main starts; a read during the dynamic
  // initialization of another variable in another translation unit could
  // come first, which the analysis cannot see: the caller gets the
  // assumption "initialized global" (declRef). A static local is
  // initialized on first use, once (staticLocal).
  bool dynamicConstGlobal(const VarDecl& vd) const {
    if (vd.hasLocalStorage() || vd.isStaticLocal() || vd.getTLSKind() != VarDecl::TLS_None) return false;
    if (vd.getASTContext().getSourceManager().isInSystemHeader(vd.getLocation())) return false;
    return libraryInitializedConstant(vd);
  }

  bool libraryInitializedConstant(const VarDecl& vd) const {
    QualType t = vd.getType();
    // A table of them (`const std::string names[] = {...};`): every element
    // is one, read by index (constTableSubscript).
    if (const auto* at = vd.getASTContext().getAsConstantArrayType(t)) {
      t = vd.getASTContext().getBaseElementType(at->getElementType());
      if (!vd.getASTContext().getBaseElementType(vd.getType()).isConstQualified()) return false;
    }
    if (t->isReferenceType() || !t.isConstQualified() || !types_.isValueType(t)) return false;
    const VarDecl* def = nullptr;
    const Expr* init = vd.getAnyInitializer(def);
    if (init == nullptr) return false;
    bool ok = true;
    std::function<void(const Stmt*)> scan = [&](const Stmt* s) {
      if (s == nullptr || !ok) return;
      // A parameter, a local or *this in the initializer of a static local:
      // the value of the first call, kept for every later one (hidden state).
      if (isa<LambdaExpr, CXXNewExpr, CXXThrowExpr, StmtExpr, CXXThisExpr>(s)) ok = false;
      const FunctionDecl* fd = nullptr;
      if (const auto* c = dyn_cast<CallExpr>(s)) fd = c->getDirectCallee();
      if (const auto* c = dyn_cast<CXXConstructExpr>(s)) fd = c->getConstructor();
      if ((isa<CallExpr>(s) || isa<CXXConstructExpr>(s)) &&
          (fd == nullptr || !fd->getASTContext().getSourceManager().isInSystemHeader(fd->getLocation())))
        ok = false;
      if (const auto* dr = dyn_cast<DeclRefExpr>(s))
        if (const auto* v = dyn_cast<VarDecl>(dr->getDecl()); v != nullptr && !v->isConstexpr())
          ok = false;  // another global (its order is not known), or a parameter or local
      for (const Stmt* k : s->children()) scan(k);
    };
    scan(init);
    return ok;
  }

  Reason staticVariable(const VarDecl& vd) const {
    if (vd.hasLocalStorage()) return std::nullopt;
    if (!holdsNoAddress(vd.getType()))
      return "uses variable '" + vd.getQualifiedNameAsString() + "' with static storage";
    if (vd.isConstexpr()) return std::nullopt;  // kompileringstidskonstant
    // `static const size_type npos = -1;` (std::string::npos): const och
    // konstant initierad, alltså en kompileringstidskonstant.
    // En out-of-line-definition kan sakna initierare även när den
    // tidigare deklarationen i klassen har en (t.ex. libstdc++:s npos).
    const VarDecl* init = nullptr;
    if (vd.getType().isConstQualified() && vd.getAnyInitializer(init) != nullptr &&
        init->isUsableInConstantExpressions(vd.getASTContext()) && init->evaluateValue() != nullptr)
      return std::nullopt;
    // STN-75: `const int table[] = {...};` är en const-array med konstant
    // initiering (ingen kod vid start) som aldrig ändras.
    if (vd.getType()->isConstantArrayType() && vd.getType().isConstant(vd.getASTContext()) &&
        vd.getAnyInitializer(init) != nullptr && init->hasConstantInitialization())
      return std::nullopt;
    return "uses variable '" + vd.getQualifiedNameAsString() + "' with static storage";
  }

  Reason declRef(const DeclRefExpr* dr) {
    const ValueDecl* d = dr->getDecl();
    if (isa<ParmVarDecl>(d)) return std::nullopt;  // typen kollad på funktionsnivå
    if (isa<EnumConstantDecl>(d)) return std::nullopt;
    if (const auto* binding = dyn_cast<BindingDecl>(d); binding != nullptr && bindingPaths_.contains(binding))
      return std::nullopt;
    if (const auto* vd = dyn_cast<VarDecl>(d)) {
      if (vd == initializing_)
        return "local variable '" + vd->getNameAsString() + "' is used in its own initializer";
      if (constantStatics_.contains(vd)) return std::nullopt;  // STN-99
      Reason r = staticVariable(*vd);
      if (r && dynamicConstGlobal(*vd)) {
        callees_.emplace("global:" + vd->getQualifiedNameAsString(),
                         Callee{vd->getQualifiedNameAsString(), "initialized global " + vd->getQualifiedNameAsString(),
                                true, ""});
        return std::nullopt;
      }
      return r;
    }
    return "unsupported reference to " + d->getQualifiedNameAsString() + " (" +
           d->getDeclKindName() + ")";
  }

  // En metod på en std-typ märkt [[gsl::Pointer]], eller en fri std-operator
  // vars parametrar alla är sådana (iteratorjämförelser).
  static bool stdLoanOperation(const FunctionDecl& fd) {
    if (!fd.getASTContext().getSourceManager().isInSystemHeader(fd.getLocation())) return false;
    if (const auto* md = dyn_cast<CXXMethodDecl>(&fd); md != nullptr && md->isInstance())
      return TypeRules::isGslPointerRecord(*md->getParent());
    if (fd.getOverloadedOperator() == OO_None || fd.getNumParams() == 0) return false;
    for (const ParmVarDecl* p : fd.parameters()) {
      const CXXRecordDecl* rd = p->getType().getNonReferenceType()->getAsCXXRecordDecl();
      if (rd == nullptr || !TypeRules::isGslPointerRecord(*rd)) return false;
    }
    return true;
  }

  // Ett uttryck av lånevärdestyp (prvalue eller glvalue).
  bool isLoanValueExpr(const Expr* e) { return types_.isLoanValue(e->getType()); }

  // Objektet i a.f / this->f / a.m(). `this` godtas: methodReason har redan
  // krävt att klassen är en värdetyp.
  Reason object(const Expr* base, bool arrow) {
    if (isa<CXXThisExpr>(base->IgnoreParenImpCasts())) return std::nullopt;
    if (arrow && types_.isLoanValue(base->getType())) return expr(base);  // p->f för en pekare
    if (arrow) {
      // o->f med en betrodd operator-> är (*o).f: anropet granskas som läsning.
      const Expr* call = stripNoOp(base);
      if (accessorObject(call) == nullptr) return "member access through pointer";
      readCalls_.insert(call);
      auto parts = callParts(call);
      if (!parts) return parts.error();
      return callWith(*parts, false);
    }
    return expr(base);
  }

  Reason member(const MemberExpr* m) {
    const ValueDecl* d = m->getMemberDecl();
    if (const auto* vd = dyn_cast<VarDecl>(d))  // statisk datamedlem
      return all(object(m->getBase(), m->isArrow()), staticVariable(*vd));
    if (!isa<FieldDecl>(d))
      return "unsupported member access: " + d->getQualifiedNameAsString();
    return object(m->getBase(), m->isArrow());
  }

  // Ett dispatchande anrop (virtuellt, inte avvirtualiserat) kan nå vilken
  // override som helst, även utanför de analyserade källorna. Det registreras
  // under en egen nyckel ("dispatch:" + usr) som aldrig har en definition, och
  // betros: anroparen får antagandet "dispatch I::f".
  // STN-128: deklarerad i projektet, inte i en systemheader.
  // Implicita deklarationer (den globala `operator delete`) har ingen plats.
  bool inProject(const FunctionDecl& f) const {
    SourceLocation at = f.getCanonicalDecl()->getLocation();
    if (at.isInvalid() || f.isImplicit()) return false;
    return !types_.context().getSourceManager().isInSystemHeader(at);
  }

  // STN-174: ett std::filesystem-anrop som frågar eller ändrar filsystemet:
  // en fri funktion med en path-parameter (utom operatorer, swap, hash_value),
  // medlemmar i katalogiteratorerna och directory_entry:s frågor.
  static bool touchesFilesystem(const FunctionDecl& f) {
    if (!f.getASTContext().getSourceManager().isInSystemHeader(f.getLocation())) return false;
    std::string q = f.getQualifiedNameAsString();
    if (!q.starts_with("std::filesystem::")) return false;
    if (const auto* md = dyn_cast<CXXMethodDecl>(&f)) {
      std::string cls = md->getParent()->getNameAsString();
      if (cls == "directory_iterator" || cls == "recursive_directory_iterator")
        return !isa<CXXDestructorDecl>(md) && !(isa<CXXConstructorDecl>(md) && md->getNumParams() == 0);
      if (cls == "directory_entry") {
        std::string n = md->getNameAsString();
        return !isa<CXXDestructorDecl>(md) && !isa<CXXConversionDecl>(md) && n != "path" &&
               !md->isOverloadedOperator() && !(isa<CXXConstructorDecl>(md) && md->getNumParams() != 1);
      }
      return false;
    }
    if (f.isOverloadedOperator()) return false;
    std::string n = f.getNameAsString();
    if (n == "swap" || n == "hash_value" || n == "u8path" || n == "begin" || n == "end") return false;
    for (const ParmVarDecl* p : f.parameters())
      if (const CXXRecordDecl* rd = p->getType().getNonReferenceType()->getAsCXXRecordDecl();
          rd != nullptr && rd->getNameAsString() == "path")
        return true;
    return false;
  }

  // STN-174: std-anrop som kör en virtuell metod i std::error_category:
  // message() och category() på error_code/error_condition, och jämförelser
  // där en error_condition ingår (`ec == std::errc::...`). Ger kategorins
  // virtuella metoder; tomt för allt annat (value(), operator bool, ==
  // mellan två error_code).
  static std::vector<const CXXMethodDecl*> errorCategoryCalls(const FunctionDecl& f) {
    if (!f.getASTContext().getSourceManager().isInSystemHeader(f.getLocation())) return {};
    auto isRec = [](QualType t, const char* name) {
      const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
      return rd != nullptr && rd->getQualifiedNameAsString() == name;
    };
    const CXXRecordDecl* holder = nullptr;  // error_code eller error_condition
    if (const auto* md = dyn_cast<CXXMethodDecl>(&f)) {
      std::string cls = md->getParent()->getQualifiedNameAsString(), n = md->getNameAsString();
      if ((cls == "std::error_code" || cls == "std::error_condition") &&
          (n == "message" || n == "category" || n == "default_error_condition"))
        holder = md->getParent();
    } else if (f.isOverloadedOperator() && f.getNumParams() == 2) {
      bool condition = false;
      for (const ParmVarDecl* p : f.parameters()) condition = condition || isRec(p->getType(), "std::error_condition");
      if (condition)
        for (const ParmVarDecl* p : f.parameters())
          if (const CXXRecordDecl* rd = p->getType().getNonReferenceType()->getAsCXXRecordDecl();
              rd != nullptr && (isRec(p->getType(), "std::error_code") || isRec(p->getType(), "std::error_condition")))
            holder = rd;
    }
    if (holder == nullptr) return {};
    const CXXRecordDecl* category = nullptr;
    for (const CXXMethodDecl* m : holder->methods())
      if (m->getNameAsString() == "category")
        category = m->getReturnType().getNonReferenceType()->getAsCXXRecordDecl();
    if (category == nullptr || category->getDefinition() == nullptr) return {};
    std::vector<const CXXMethodDecl*> out;
    for (const CXXMethodDecl* m : category->getDefinition()->methods())
      if (m->isVirtual() && !isa<CXXDestructorDecl>(m)) out.push_back(m);
    return out;
  }

  // [rand.device]: std::random_device as std declares it.
  bool randomDevice(QualType t) const {
    return !t.isNull() && randomDevice(t->getAsCXXRecordDecl());
  }
  bool randomDevice(const CXXRecordDecl* rd) const {
    return rd != nullptr && rd->getQualifiedNameAsString() == "std::random_device" &&
           types_.context().getSourceManager().isInSystemHeader(rd->getLocation());
  }
  void randomDeviceInput() {
    callees_.emplace("input:std::random_device",
                     Callee{"std::random_device", "input std::random_device", true, ""});
  }
  // A local std::random_device: built by std's default constructor (or with
  // a token that is a literal), not const or volatile, never a copy.
  bool valarrayExpression(QualType t) const {
    const auto* spec = t.isNull() ? nullptr : dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
    return spec != nullptr && spec->getSpecializedTemplate()->getQualifiedNameAsString() == "std::_Expr" &&
           types_.context().getSourceManager().isInSystemHeader(spec->getLocation());
  }
  bool randomDeviceObject(const Expr* e) {
    const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParens());
    const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    if (vd == nullptr || !vd->isLocalVarDecl() || !randomDevice(vd->getType())) return false;
    ASTContext& ctx = const_cast<ASTContext&>(types_.context());
    const Expr* child = e;
    for (int up = 0; up < 4; ++up) {
      auto parents = ctx.getParents(*child);
      if (parents.size() != 1) return false;
      const auto* p = parents[0].get<Expr>();
      if (p == nullptr) return false;
      const CXXMethodDecl* m = nullptr;
      if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(p); oc != nullptr && oc->getOperator() == OO_Call &&
                                                             oc->getNumArgs() == 1 && oc->getArg(0) == child)
        m = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
      if (const auto* me = dyn_cast<MemberExpr>(p); me != nullptr && me->getBase() == child) {
        auto pp = ctx.getParents(*me);
        const auto* mc = pp.size() == 1 ? pp[0].get<CXXMemberCallExpr>() : nullptr;
        if (mc != nullptr) m = mc->getMethodDecl();
        else return false;
      }
      if (m != nullptr) {
        std::string n = m->getNameAsString();
        return randomDevice(m->getParent()) && (n == "operator()" || n == "entropy" || n == "min" || n == "max");
      }
      if (!isa<ImplicitCastExpr, ParenExpr>(p)) return false;
      child = p;
    }
    return false;
  }
  Reason randomDeviceLocal(const VarDecl& vd) {
    std::string head = "local variable '" + localName(vd) + "' of type std::random_device";
    if (vd.getType().isConstQualified() || vd.getType().isVolatileQualified())
      return head + " shall not be const or volatile";
    const auto* ce = vd.getInit() != nullptr ? dyn_cast<CXXConstructExpr>(vd.getInit()->IgnoreImplicit()) : nullptr;
    if (ce == nullptr || !inSystemHeader(*ce->getConstructor()) || ce->getConstructor()->isCopyOrMoveConstructor())
      return head + " is not constructed by std";
    for (const Expr* a : ce->arguments()) {
      if (isa<CXXDefaultArgExpr>(a)) continue;
      const Expr* in = a->IgnoreImplicit();
      if (const auto* c = dyn_cast<CXXConstructExpr>(in); c != nullptr && c->getNumArgs() >= 1)
        in = c->getArg(0)->IgnoreImplicit();
      if (!isa<StringLiteral>(in->IgnoreParenImpCasts())) return head + " is constructed with a token that is not a literal";
    }
    randomDeviceInput();
    return std::nullopt;
  }

  static bool specialMath(const FunctionDecl& f) {
    if (!f.getDeclContext()->getRedeclContext()->isStdNamespace() && f.getQualifiedNameAsString().rfind("std::", 0) != 0)
      return false;
    if (!inSystemHeader(f)) return false;
    std::string n = f.getNameAsString();
    static const std::set<std::string> names = {
        "assoc_laguerre", "assoc_legendre", "beta", "comp_ellint_1", "comp_ellint_2", "comp_ellint_3",
        "cyl_bessel_i", "cyl_bessel_j", "cyl_bessel_k", "cyl_neumann", "ellint_1", "ellint_2", "ellint_3",
        "expint", "hermite", "laguerre", "legendre", "riemann_zeta", "sph_bessel", "sph_legendre",
        "sph_neumann"};
    // The float and long double forms end in f and l (cyl_bessel_jf).
    return names.contains(n) || ((n.ends_with('f') || n.ends_with('l')) && names.contains(n.substr(0, n.size() - 1)));
  }

  // The class template (or class) a method of the library belongs to.
  static std::string templateOfParent(const CXXMethodDecl& m) {
    const CXXRecordDecl* cls = m.getParent();
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(cls))
      return spec->getSpecializedTemplate()->getQualifiedNameAsString();
    return cls->getQualifiedNameAsString();
  }

  static QualType bareType(QualType t) { return t.getNonReferenceType().getCanonicalType().getUnqualifiedType(); }

  // std operations in the built-in trust whose contract is narrow (a
  // precondition that breaks into undefined behaviour), or that would put a
  // loan where the loan model cannot follow it. The wide forms stay trusted.
  // the view functions hold only inside the view block of
  // rangeFor, where the preconditions and the callables are checked. A view
  // in a variable, or one used with its iterators by hand (`iota(a,
  // b).begin()` with a > b), is not covered. There they get the alias
  // "range-for:" + name, which is what the built-in trust names; a user's
  // trust file that names the function itself still trusts it everywhere.
  bool viewTrust(const FunctionDecl& callee) const {
    static const std::set<std::string> names = {
        "std::ranges::views::__adaptor::operator|",
        "std::ranges::views::__adaptor::_RangeAdaptor::operator()",
        "std::ranges::views::_Iota::operator()",
        "std::ranges::iota_view::begin",       "std::ranges::iota_view::end",
        "std::ranges::filter_view::begin",     "std::ranges::filter_view::end",
        "std::ranges::transform_view::begin",  "std::ranges::transform_view::end",
        "std::ranges::reverse_view::begin",    "std::ranges::reverse_view::end",
        "std::ranges::take_view::begin",       "std::ranges::take_view::end",
        "std::ranges::drop_view::begin",       "std::ranges::drop_view::end"};
    return names.contains(trustName(callee));
  }

  Reason narrowStdContract(const FunctionDecl& callee) {
    const auto* m = dyn_cast<CXXMethodDecl>(&callee);
    const std::string cls = m != nullptr ? templateOfParent(*m) : "";
    const std::string shown = trustName(callee);
    // [flat.set.cons], [flat.map.cons], [flat.map.modifiers]: with
    // sorted_unique or sorted_equivalent, and in replace(), the containers
    // must already be sorted (and unique); flat_map(keys, values) needs keys
    // and values of the same length.
    bool flatMap = cls == "std::flat_map" || cls == "std::flat_multimap" || cls == "std::_Flat_map_impl";
    bool flat = flatMap || cls == "std::flat_set" || cls == "std::flat_multiset" || cls == "std::_Flat_set_impl";
    if (flat) {
      for (const ParmVarDecl* p : callee.parameters())
        if (const CXXRecordDecl* t = bareType(p->getType())->getAsCXXRecordDecl()) {
          std::string n = t->getQualifiedNameAsString();
          if (n == "std::sorted_unique_t" || n == "std::sorted_equivalent_t")
            return "calls '" + shown + "' with " + n.substr(0, n.size() - 2) +
                   " (the input must already be sorted; a precondition Stone does not check)";
        }
      if (m->getNameAsString() == "replace")
        return "calls '" + shown + "' (the new containers must be sorted" + (flatMap ? " and of the same length" : "") +
               "; a precondition Stone does not check)";
      const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(m->getParent());
      if (flatMap && isa<CXXConstructorDecl>(m) && spec != nullptr && spec->getTemplateArgs().size() > 4 &&
          callee.getNumParams() >= 2) {
        QualType keys = bareType(spec->getTemplateArgs()[3].getAsType());
        QualType values = bareType(spec->getTemplateArgs()[4].getAsType());
        if (bareType(callee.getParamDecl(0)->getType()) == keys && bareType(callee.getParamDecl(1)->getType()) == values)
          return "calls '" + shown + "' with separate keys and values (they must have the same length; a "
                 "precondition Stone does not check)";
      }
    }
    // [any.nonmembers]: any_cast of a pointer gives a pointer, null on the
    // wrong type. The type that std::any holds, or that any_cast takes out,
    // must be a value without loans: the loan model does not follow a loan
    // into std::any (`a = std::string_view(s)`).
    std::string fn = callee.getQualifiedNameAsString();
    bool anyCast = fn == "std::any_cast";
    if (cls == "std::any" || anyCast || fn == "std::make_any") {
      if (anyCast)
        for (const ParmVarDecl* p : callee.parameters())
          if (p->getType()->isPointerType())
            return std::string("calls std::any_cast with a pointer (it gives a pointer, null on the wrong type)");
      if (const TemplateArgumentList* ta = callee.getTemplateSpecializationArgs();
          ta != nullptr && ta->size() > 0 && (*ta)[0].getKind() == TemplateArgument::Type) {
        QualType t = bareType((*ta)[0].getAsType());
        if (const CXXRecordDecl* rd = t->getAsCXXRecordDecl(); rd != nullptr && rd->getQualifiedNameAsString() == "std::any")
          return std::nullopt;
        if (types_.isLoanValue(t))
          return "std::any with " + types_.typeName(t) + ", which borrows (the loan model does not follow a loan into "
                 "std::any)";
        if (auto w = types_.whyNotValue(t)) return "std::any with " + types_.typeName(t) + *w;
        // std::any copies and destroys the value through its manager, a
        // function pointer that the scan of the library's code does not
        // follow: the program's copy, move and destructor are callees here.
        if (auto r = destroyed(t)) return r;
        if (const CXXRecordDecl* rd = t->getAsCXXRecordDecl(); rd != nullptr && rd->hasDefinition())
          for (const CXXConstructorDecl* c : rd->getDefinition()->ctors())
            if ((c->isCopyConstructor() || c->isMoveConstructor()) && !c->isTrivial() && !c->isDeleted())
              if (auto r = recordUserCode(*c)) return r;
      }
    }
    // [unord.hash]: std::hash of a scalar or a string is std's own code; for
    // other types it may call the program's hash, which the trust does not
    // cover.
    if (m != nullptr && m->getNameAsString() == "operator()" && cls == "std::hash") {
      const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(m->getParent());
      QualType t = spec != nullptr && spec->getTemplateArgs().size() > 0 &&
                           spec->getTemplateArgs()[0].getKind() == TemplateArgument::Type
                       ? bareType(spec->getTemplateArgs()[0].getAsType())
                       : QualType();
      if (t.isNull() || !t->isScalarType())
        return "calls '" + shown + "' (std::hash is trusted for scalars and strings only)";
    }
    return std::nullopt;
  }

  // STN-190: std::async(f, args...) or std::async(policy, f, args...) that
  // shares nothing with the task: f is a function of the program (by name)
  // or a lambda expression whose captures are copies of value types and that
  // is not mutable, every argument is a value type (copied in the calling
  // thread, [futures.async]/3.1: no std::ref, std::cref, pointer, view or
  // iterator), and the result is a value type or void. tasks: the functions
  // that run in the other thread.
  Reason asyncCall(const CallExpr& call, std::vector<std::pair<const FunctionDecl*, std::string>>& tasks) {
    unsigned i = 0;
    if (call.getNumArgs() > 0) {
      QualType p = call.getArg(0)->getType().getCanonicalType().getUnqualifiedType();
      if (const auto* et = p->getAs<EnumType>(); et != nullptr && et->getDecl()->getQualifiedNameAsString() == "std::launch")
        i = 1;
    }
    if (i >= call.getNumArgs()) return std::string("std::async without a function (STN-190)");
    const Expr* f = call.getArg(i);
    std::string who;                     // the callable, as messages name it
    std::vector<QualType> copied;        // types whose special members run in the task's thread
    // F&& binds a function lvalue without decay: `std::async(sum, v)`.
    const FunctionDecl* named = functionName(f);
    if (const auto* dr = dyn_cast<DeclRefExpr>(f->IgnoreParenImpCasts()); named == nullptr && dr != nullptr)
      if (const auto* fd = dyn_cast<FunctionDecl>(dr->getDecl());
          fd != nullptr && !(isa<CXXMethodDecl>(fd) && cast<CXXMethodDecl>(fd)->isInstance()))
        named = fd;
    if (named != nullptr) {
      if (inSystemHeader(*named)) return "calls std::async with the std function '" + displayName(*named) + "' (STN-190)";
      who = "'" + named->getNameAsString() + "'";
      tasks.emplace_back(named, who);
      // The stored copy initializes the parameter in the task's thread: a
      // converting constructor of the parameter's type may run there.
      for (const ParmVarDecl* p : named->parameters()) copied.push_back(p->getType().getNonReferenceType());
      if (!named->getReturnType()->isVoidType()) copied.push_back(named->getReturnType().getNonReferenceType());
    } else if (const LambdaExpr* le = lambdaArgument(f)) {
      const CXXRecordDecl* cls = le->getLambdaClass();
      if (!types_.valueClosure(*cls))
        return std::string("calls std::async with a lambda that captures by reference, captures this or a type "
                           "that is not a value type, or is mutable: the task would share it (STN-190)");
      for (const FieldDecl* fd : cls->fields())
        if (types_.borrows(fd->getType()))
          return "calls std::async with a lambda that captures a " + types_.typeName(fd->getType()) +
                 ", which borrows: the task would share what it borrows (STN-190)";
      std::string shown = "'lambda at line " +
                          std::to_string(cls->getASTContext().getSourceManager().getPresumedLineNumber(cls->getLocation())) + "'";
      who = shown;
      // The closure is moved into the shared state and destroyed in the
      // task's thread, with every capture.
      for (const FieldDecl* fd : cls->fields()) copied.push_back(fd->getType());
      std::vector<const CXXMethodDecl*> ops;
      if (const FunctionTemplateDecl* tmpl = cls->getDependentLambdaCallOperator()) {
        for (const FunctionDecl* s : tmpl->specializations())
          if (const auto* m = dyn_cast<CXXMethodDecl>(s)) ops.push_back(m);
      } else if (const CXXMethodDecl* op = cls->getLambdaCallOperator()) {
        ops.push_back(op);
      }
      if (ops.empty()) return std::string("calls std::async with a lambda without an instantiated call operator (STN-190)");
      // The body is checked as part of this function; what it calls runs in
      // the other thread: std there is checked here, the program's own
      // functions transitively where the verdicts are known (Classify).
      for (const CXXMethodDecl* op : ops) {
        // A default argument is evaluated where std::async's invoke calls the
        // lambda, in the task's thread, and is no part of the body.
        for (const ParmVarDecl* p : op->parameters())
          if (p->hasDefaultArg())
            return "calls std::async with " + shown + ", which has a default argument for '" +
                   p->getNameAsString() + "', evaluated in the task's thread (STN-190)";
        // As for a named function: the stored copies initialize the call
        // operator's parameters in the task's thread (a converting
        // constructor may run there), and the result is moved from there.
        for (const ParmVarDecl* p : op->parameters()) copied.push_back(p->getType().getNonReferenceType());
        if (!op->getReturnType()->isVoidType()) copied.push_back(op->getReturnType().getNonReferenceType());
        const LambdaBody& body = lambdaBody(*op);
        if (body.reason) return "in lambda argument: " + *body.reason;
        for (const auto& [key, c] : body.callees) {
          if (key.starts_with(kAsyncPrefix) || key.starts_with(kOrderPrefix)) continue;
          bool leaf = !key.starts_with("c:") || c.qualifiedName.starts_with("std::") ||
                      c.qualifiedName.starts_with("__gnu_cxx::") || c.qualifiedName.find(' ') != std::string::npos;
          if (leaf) {
            if (auto r = asyncLeafProblem(key, c))
              return "calls std::async with " + shown + ", which runs in another thread and " + *r + " (STN-190)";
          } else {
            tasks.emplace_back(nullptr, shown + "|" + key);
          }
        }
      }
    } else {
      return std::string("calls std::async with something other than the name of a function or a lambda "
                         "expression (STN-190)");
    }
    for (unsigned j = i + 1; j < call.getNumArgs(); ++j) {
      const Expr* a = call.getArg(j);
      QualType at = a->getType().getNonReferenceType().getUnqualifiedType();
      if (const CXXRecordDecl* rd = at->getAsCXXRecordDecl();
          rd != nullptr && rd->getQualifiedNameAsString() == "std::reference_wrapper")
        return "calls std::async with " + sourceOf(a) + ", which shares it with the task (STN-190)";
      if (auto w = types_.whyNotValue(at))
        return "calls std::async with the argument " + sourceOf(a) + " of type " + types_.typeName(at) +
               ", which is not a value type" + *w + " (STN-190)";
      if (types_.borrows(at))
        return "calls std::async with the argument " + sourceOf(a) + " of type " + types_.typeName(at) +
               ", which borrows: the task would share what it borrows (STN-190)";
      copied.push_back(at);
    }
    // The result is moved into the shared state in the task's thread.
    if (const auto* fs = dyn_cast_or_null<ClassTemplateSpecializationDecl>(call.getType()->getAsCXXRecordDecl());
        fs != nullptr && fs->getTemplateArgs().size() == 1 && fs->getTemplateArgs()[0].getKind() == TemplateArgument::Type &&
        !fs->getTemplateArgs()[0].getAsType()->isVoidType())
      copied.push_back(fs->getTemplateArgs()[0].getAsType().getNonReferenceType());
    // The copies are moved (or converted) and destroyed in the task's thread:
    // the program's constructors, destructors and conversion functions of
    // those types, through fields, bases and template arguments, are tasks too.
    std::set<const CXXRecordDecl*> seen;
    Reason bad;
    std::function<void(QualType, int)> special;
    // An expression evaluated in the task's thread (a default member
    // initializer, a default argument): the program's functions it calls are
    // tasks, std there is checked here, and a lambda in it is not followed.
    std::function<void(const Expr*, const std::string&)> evaluatedInTask = [&](const Expr* e,
                                                                               const std::string& what) {
      std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
        if (s == nullptr || bad) return;
        if (isa<LambdaExpr>(s)) {
          bad = "calls std::async with " + who + ", whose thread evaluates " + what +
                ", which holds a lambda (STN-190)";
          return;
        }
        const FunctionDecl* fn = nullptr;
        if (const auto* c = dyn_cast<CallExpr>(s)) fn = c->getDirectCallee();
        else if (const auto* c = dyn_cast<CXXConstructExpr>(s)) fn = c->getConstructor();
        if (fn != nullptr) {
          if (inSystemHeader(*fn)) {
            Callee c{displayName(*fn), trustName(*fn), true, ""};
            if (auto r = asyncLeafProblem(usrOf(*fn), c))
              bad = "calls std::async with " + who + ", whose thread evaluates " + what + ", which " + *r + " (STN-190)";
          } else if (!fn->isImplicit() && !fn->isDefaulted()) {
            const FunctionDecl* def = fn->getDefinition() != nullptr ? fn->getDefinition() : fn;
            tasks.emplace_back(def, who + " (whose thread evaluates " + what + ")");
          }
          if (const auto* ctor = dyn_cast<CXXConstructorDecl>(fn)) special(types_.context().getCanonicalTagType(ctor->getParent()), 1);
        }
        if (const auto* d = dyn_cast<CXXDefaultArgExpr>(s)) walk(d->getExpr());
        if (const auto* d = dyn_cast<CXXDefaultInitExpr>(s)) walk(d->getExpr());
        for (const Stmt* c : s->children()) walk(c);
      };
      walk(e);
    };
    special = [&](QualType ty, int depth) {
      ty = ty.getCanonicalType();
      if (depth > 8) return;
      if (const auto* arr = ty->getAsArrayTypeUnsafe()) return special(arr->getElementType(), depth + 1);
      const CXXRecordDecl* rd = ty->getAsCXXRecordDecl();
      if (rd == nullptr || !rd->hasDefinition()) return;
      rd = rd->getDefinition();
      if (!seen.insert(rd).second) return;
      if (const auto* s = dyn_cast<ClassTemplateSpecializationDecl>(rd))
        for (QualType a : typeArguments(*s)) special(a, depth + 1);  // a pack too: std::tuple<int, M>
      if (rd->getASTContext().getSourceManager().isInSystemHeader(rd->getLocation())) return;
      std::string of = " (whose thread runs '";
      // An implicit or defaulted special member is made of the members' and
      // bases' ones (followed below) and the fields' default member
      // initializers (walked below).
      auto add = [&](const FunctionDecl* m) {
        if (m == nullptr || m->isImplicit() || m->isDefaulted()) return;
        const FunctionDecl* def = m->getDefinition() != nullptr ? m->getDefinition() : m;
        tasks.emplace_back(def, who + of + displayName(*def) + "')");
        for (const ParmVarDecl* p : def->parameters())  // a default argument is evaluated there too
          if (p->hasDefaultArg() && !p->hasUninstantiatedDefaultArg() && !p->hasUnparsedDefaultArg())
            evaluatedInTask(p->getDefaultArg(), "a default argument of '" + displayName(*def) + "'");
      };
      for (const CXXConstructorDecl* c : rd->ctors()) add(c);
      for (const Decl* d : rd->decls())
        if (const auto* ft = dyn_cast<FunctionTemplateDecl>(d))
          for (const FunctionDecl* s : ft->specializations())
            // A specialization that overload resolution only declared is
            // never called: not used, implicit, without a body. One that is
            // used stays, with or without a body here (`extern template`
            // keeps the body in another translation unit).
            if (isa<CXXConstructorDecl, CXXConversionDecl>(s) &&
                (s->isDefined() || s->isUsed() || s->getTemplateSpecializationKind() != TSK_ImplicitInstantiation))
              add(s);
      add(rd->getDestructor());
      for (const CXXMethodDecl* m : rd->methods())
        if (isa<CXXConversionDecl>(m)) add(m);
      for (const FieldDecl* fd : rd->fields()) {
        // `long v = side();`: run by any constructor that does not set v,
        // an implicit, defaulted or inherited one too.
        if (const Expr* init = fd->getInClassInitializer())
          evaluatedInTask(init, "the initializer of '" + fd->getNameAsString() + "'");
        special(fd->getType(), depth + 1);
      }
      for (const CXXBaseSpecifier& b : rd->bases()) special(b.getType(), depth + 1);
    };
    for (QualType ty : copied) special(ty, 0);
    return bad;
  }

  Reason recordCallee(const FunctionDecl& callee, bool dispatch = false) {
    // remove_prefix(n) and remove_suffix(n) of
    // std::basic_string_view and of a view type (STN-173), and a member of a
    // view type in S's remove_suffix form (pop_back: `--size_`), require
    // n <= size(): after a larger n the size wraps, and no later index check
    // on size() can see it. An assumption in the verdict, Silver's to prove.
    if (const auto* m = dyn_cast<CXXMethodDecl>(&callee); m != nullptr && m->isInstance()) {
      std::string n = m->getNameAsString();
      bool shrinkName = n == "remove_prefix" || n == "remove_suffix";
      std::optional<std::string> amount;
      if (shrinkName && inSystemHeader(*m) && m->getParent()->getName() == "basic_string_view") amount = "n";
      else if (auto v = viewOf(*m->getParent(), types_.trust())) {
        if (shrinkName && matchesViewMember(*m, *v)) amount = "n";
        else if (auto a = suffixShrink(*m, *v)) amount = *a;
      }
      if (amount) {
        std::string what = m->getParent()->getQualifiedNameAsString() + "::" + n + ": " + *amount + " <= size()";
        callees_.emplace("precondition:" + what, Callee{what, "precondition " + what, true, ""});
      }
    }
    // [time.clock]: now() of steady_clock, system_clock (and
    // high_resolution_clock, an alias of one of them) reads the system's
    // clock: input, like std::cin.
    if (const auto* m = dyn_cast<CXXMethodDecl>(&callee); m != nullptr && m->getNameAsString() == "now" &&
                                                          inSystemHeader(*m)) {
      std::string clock = m->getParent()->getQualifiedNameAsString();
      for (const char* known : {"steady_clock", "system_clock"})
        if (clock == std::string("std::chrono::") + known || clock == std::string("std::chrono::_V2::") + known) {
          std::string name = "std::chrono::" + std::string(known) + "::now";
          callees_.emplace("input:" + name, Callee{name, "input " + name, true, ""});
          return std::nullopt;
        }
    }
    // [sf.cmath]: libstdc++'s special math functions throw
    // std::domain_error outside their domain, an assumption Silver proves is
    // not thrown (SLV-43), as for std::string::at.
    if (specialMath(callee))
      callees_.emplace("throws:std::domain_error", Callee{"std::domain_error", "throws std::domain_error", true, ""});
    // [rand.device]: g(), entropy(), min() and max() on a std::random_device
    // read the operating system (as input, like std::cin).
    if (const auto* m = dyn_cast<CXXMethodDecl>(&callee); m != nullptr && randomDevice(m->getParent())) {
      std::string n = m->getNameAsString();
      if (n == "operator()" || n == "entropy" || n == "min" || n == "max") {
        randomDeviceInput();
        return std::nullopt;
      }
    }
    if (inSystemHeader(callee))
      if (auto r = narrowStdContract(callee)) return r;
    // Operationer på std-iteratorer och -vyer ([[gsl::Pointer]]: *, ->, ++,
    // ==, ...) registreras inte, som i range-for: deras låneeffekter står i
    // std-sammanfattningarna och kontrolleras av lånemodellen.
    if (stdLoanOperation(callee)) return std::nullopt;
    if (conditionHint(callee)) return std::nullopt;
    // STN-5: ett anrop av en C-variadisk funktion (`...`), också en
    // betrodd. En trust-post gäller argument av de deklarerade typerna; för
    // `...` finns inga (printf läser dem ur formatsträngen). Variadiska mallar
    // är inte variadiska här: varje instans har sina parametertyper.
    if (callee.isVariadic())
      return "calls the variadic function '" + callee.getQualifiedNameAsString() +
             "' (the arguments for '...' have no declared types)";
    std::string usr = usrOf(callee);
    if (usr.empty()) return "calls '" + callee.getNameAsString() + "' (no USR)";
    // STN-174: filsystemet under antagandet att ingen annan rör filerna, och
    // std::error_category:s virtuella metoder bara utan egna kategorier.
    if (touchesFilesystem(callee))
      callees_.emplace(std::string(kFilesystemKey), Callee{"filesystem", "filesystem: no race", true, ""});
    for (const CXXMethodDecl* m : errorCategoryCalls(callee))
      if (std::string u = usrOf(*m); !u.empty())
        callees_.emplace(std::string(kNoOverridePrefix) + u, Callee{displayName(callee), trustName(callee), true, ""});
    if (dispatch) {
      callees_.emplace(std::string(kDispatchPrefix) + usr, Callee{displayName(callee), "dispatch " + trustName(callee), true, ""});
      return std::nullopt;
    }
    // STN-190: std::async in the form that shares nothing with the task, and
    // the members of std::future that such a call needs.
    if (trustName(callee) == "std::async") {
      const CallExpr* call = currentCall(callee);
      if (call == nullptr) return std::string("std::async other than in a call (STN-190)");
      std::vector<std::pair<const FunctionDecl*, std::string>> tasks;
      if (auto r = asyncCall(*call, tasks)) return r;
      for (const auto& [task, shown] : tasks) {
        // A lambda's task is what its body calls of the program ("shown|usr").
        std::string u = task != nullptr ? usrOf(*task) : shown.substr(shown.find('|') + 1);
        std::string s = task != nullptr ? shown : shown.substr(0, shown.find('|'));
        if (!u.empty()) callees_.emplace(std::string(kAsyncPrefix) + u, Callee{s, "std::async task", true, ""});
      }
      Callee called{displayName(callee), "std::async", true, ""};
      called.at = callSite();
      callees_.emplace(usr, called);
      return recordUserCode(callee);
    }
    if (const auto* m = dyn_cast<CXXMethodDecl>(&callee);
        m != nullptr && inSystemHeader(*m) && TypeRules::isFutureRecord(m->getParent())) {
      if (const auto* ctor = dyn_cast<CXXConstructorDecl>(m); ctor != nullptr && !ctor->isMoveConstructor())
        return std::string("a std::future that std::async did not make holds no shared state (STN-190)");
      std::string n = m->getNameAsString();
      bool known = isa<CXXConstructorDecl>(m) || isa<CXXDestructorDecl>(m) || n == "get" || n == "wait" ||
                   n == "valid" || (n == "operator=" && m->isMoveAssignmentOperator());
      if (!known) return "calls std::future::" + n + " (" + std::string(threadsNotSupported) + ")";
      callees_.emplace(usr, Callee{displayName(callee), "std::future::" + n, true, ""});
      return std::nullopt;
    }
    // STN-170: utskrifter redovisas som `output std::println` (som `output
    // std::cout`), så att allt som skriver ut går att söka fram; trust-listan
    // matchar fortfarande det vanliga namnet (alias). format skriver inget.
    if (printsOutput(callee)) {
      Callee called{displayName(callee), "output " + trustName(callee), hasAnnotation(callee, "pork::trusted"),
                    trustName(callee), inProject(callee)};
      called.at = callSite();
      callees_.emplace(usr, called);
      return recordUserCode(callee);
    }
    // STN-177: en sorterande algoritm med <=, >=, == eller != som jämförare.
    // A niebloid (std::ranges::sort) is named by its alias.
    if (types_.ordersBy(trustName(callee)) || types_.ordersBy(trustAlias(callee))) {
      for (const ParmVarDecl* p : callee.parameters())
        if (auto bad = invalidOrdering(p->getType()))
          return "calls " + trustName(callee) + " with the comparator " + *bad +
                 ", which is not a strict weak ordering (STN-177, [alg.sorting])";
      if (const CallExpr* call = currentCall(callee))
        for (const Expr* arg : call->arguments())
          if (auto bad = nonStrictComparator(arg))
            return "calls " + trustName(callee) + " with the comparator " + *bad +
                   ", which is not a strict weak ordering (STN-177, [alg.sorting])";
      // a comparator that may change the elements it compares.
      if (const CallExpr* call = currentCall(callee))
        for (const Expr* arg : call->arguments())
          if (auto bad = writingComparator(arg))
            return "calls " + trustName(callee) + " with the comparator " + *bad + kWritingComparator;
      // a comparator from the program is assumed to be a strict weak
      // order; Silver proves it on the function that compares.
      std::vector<std::pair<const FunctionDecl*, std::string>> cmps;
      for (const ParmVarDecl* p : callee.parameters())
        for (auto& c : comparatorsOfType(p->getType())) cmps.push_back(std::move(c));
      if (const CallExpr* call = currentCall(callee))
        for (const Expr* arg : call->arguments())
          for (auto& c : programComparators(arg)) cmps.push_back(std::move(c));
      // with no comparator of the program, the elements' own operator<
      // (operator> for std::greater) is the function that compares.
      if (const CallExpr* call = currentCall(callee); call != nullptr && cmps.empty())
        if (auto own = elementOrdering(*call, callee)) {
          for (const FunctionDecl* op : *own) {
            std::string shown = orderingName(*op);
            if (auto bad = nonStrictBody(op) ? nonStrictBody(op) : nonStrictMember(op))
              return "calls " + trustName(callee) + ", which compares by " + shown + " (" + *bad +
                     "), which is not a strict weak ordering (STN-177, [alg.sorting])";
            if (auto bad = writingOrdering(*op))
              return "calls " + trustName(callee) + ", which compares by " + shown + " (" + *bad + ")" +
                     kWritingComparator;
            cmps.emplace_back(op, shown);
          }
        }
      for (const auto& [cmp, shown] : cmps)
        if (std::string u = usrOf(*cmp); !u.empty())
          callees_.emplace(std::string(kOrderPrefix) + u, Callee{shown, "strict weak order " + shown, true, ""});
    }
    // STN-189: a predicate, transform's op or accumulate's binary_op
    // shall not modify the elements it is given ([algorithms.requirements],
    // [alg.transform], [accumulate]); one that takes an element as a non-const
    // reference may, as a comparator may.
    if (types_.readsThrough(trustName(callee)) || types_.readsThrough(trustAlias(callee)))
      if (const CallExpr* call = currentCall(callee))
        for (const Expr* arg : call->arguments())
          if (auto bad = writingComparator(arg))
            return "calls " + trustName(callee) + " with " + *bad +
                   ", which may change the elements it is given (STN-189, [algorithms.requirements])";
    Callee called{displayName(callee), trustName(callee), hasAnnotation(callee, "pork::trusted"),
                  trustAlias(callee), inProject(callee), assumptionGroup(callee)};
    called.at = callSite();
    if (viewTrust(callee) && viewArgument_) {
      called.alias = "view-argument:" + trustName(callee);
    } else if (viewTrust(callee)) {
      if (!viewRangeFor_) {
        called.alias.clear();
        // The same view function inside a range-for, elsewhere in the
        // function, must not lend its alias here: its own key.
        usr = "view-outside-range-for:" + usr;
      } else {
        called.alias = "range-for:" + trustName(callee);
      }
    }
    callees_.emplace(usr, called);
    // STN-67: egen kod som std-funktionen kör är också anrop.
    if (types_.context().getSourceManager().isInSystemHeader(callee.getLocation())) return recordUserCode(callee);
    return std::nullopt;
  }

 public:
  // STN-67/68: de egna funktioner som f kör (f själv om den är skriven av
  // användaren, annars det som dess kropp, implicita medlemmar och std når).
  Reason recordUserCode(const FunctionDecl& f) {
    for (const FunctionDecl* user : userCode_.from(f)) {
      std::string u = usrOf(*user);
      if (u.empty()) return "calls '" + user->getNameAsString() + "' (no USR)";
      callees_.emplace(u, Callee{displayName(*user), trustName(*user), hasAnnotation(*user, "pork::trusted"),
                                 trustAlias(*user), inProject(*user)});
    }
    // STN-122: en implicit standardkonstruktor som std-koden kör granskas som
    // i egen kod (STN-66/104): varje fält får ett värde, och en fältinitierare
    // läser inget senare fält.
    std::vector<const CXXConstructorDecl*> ctors = userCode_.implicitCtors();
    for (const CXXConstructorDecl* ctor : ctors)
      if (auto r = defaultInit(*ctor->getParent(), true))
        return "in the implicit default constructor of " + recordName(*ctor->getParent()) + ", run by '" +
               f.getQualifiedNameAsString() + "': " + *r;
    // Standardargument och fältinitierare i användarkod som den här koden
    // utvärderar (`std::vector<Setting> v(3)` med `Setting(unsigned =
    // current_setting)`): de granskas som om de stod här.
    std::vector<const Expr*> evaluated = userCode_.exprs();
    for (const Expr* e : evaluated) {
      if (staticStringInit(e, e->getType())) continue;  // ett `const char*`-startvärde
      if (auto r = e->getType()->isConstantArrayType() ? arrayElements(e) : expr(e)) return r;
    }
    return std::nullopt;
  }

  // STN-68: ett objekt av typen t förstörs här.
  Reason destroyed(QualType t) {
    if (t.isNull() || t->isReferenceType()) return std::nullopt;
    t = t.getCanonicalType();
    while (const auto* a = dyn_cast<ArrayType>(t.getTypePtr())) t = a->getElementType().getCanonicalType();
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition()) return std::nullopt;
    const CXXDestructorDecl* d = rd->getDefinition()->getDestructor();
    if (d == nullptr || d->isTrivial()) return std::nullopt;
    return recordUserCode(*d);
  }

  // STN-68: fälten och baserna förstörs efter en destruktors kropp.
  Reason destroyedMembers(const CXXRecordDecl& rd) {
    for (const Subobject& o : subobjects(rd))
      if (auto r = destroyed(o.type())) return r;
    return std::nullopt;
  }

 private:

  // Kan användarkod som `callee` (i std) når skriva ett objekt av typen `t`?
  // En icke-const metod i t:s klass (en konverteringsfunktion), eller en
  // funktion med en icke-const referensparameter till t.
  bool userCodeMayWrite(const FunctionDecl& callee, QualType t) const {
    QualType key = t.getCanonicalType().getUnqualifiedType();
    const CXXRecordDecl* rd = key->getAsCXXRecordDecl();
    UserCodeScan scan(types_.context().getSourceManager());  // egen: userCode_ minns det redan sedda
    for (const FunctionDecl* f : scan.from(callee)) {
      if (const auto* md = dyn_cast<CXXMethodDecl>(f);
          md != nullptr && rd != nullptr && md->isInstance() && !md->isConst() &&
          md->getParent()->getCanonicalDecl() == rd->getCanonicalDecl())
        return true;
      for (const ParmVarDecl* p : f->parameters()) {
        const auto* r = p->getType()->getAs<ReferenceType>();
        if (r == nullptr || r->getPointeeType().isConstQualified()) continue;
        QualType pt = r->getPointeeType().getCanonicalType().getUnqualifiedType();
        if (pt == key || pt->isTemplateTypeParmType()) return true;
      }
    }
    return false;
  }

  // Forwarding-referens (U&& där U är funktionens templateparameter) i en
  // funktion från en systemheader: behandlas som en läsning. Det ingår i att
  // lita på den funktionen (t.ex. std::optional(U&&), value_or(U&&)).
  static bool isTrustedForwarding(const FunctionDecl& callee, unsigned i) {
    if (!callee.getASTContext().getSourceManager().isInSystemHeader(callee.getLocation()))
      return false;
    const FunctionDecl* pattern = callee.getTemplateInstantiationPattern();
    if (pattern == nullptr || pattern->getNumParams() == 0) return false;
    // Ett parameterpaket (Args&&... args) står för resten av argumenten.
    const ParmVarDecl* last = pattern->getParamDecl(pattern->getNumParams() - 1);
    bool pack = last->isParameterPack();
    if (i >= pattern->getNumParams() - (pack ? 1 : 0) && !pack) return false;
    const ParmVarDecl* p = i < pattern->getNumParams() - (pack ? 1 : 0) ? pattern->getParamDecl(i) : last;
    QualType pt = p->getType();
    if (const auto* pe = pt->getAs<PackExpansionType>()) pt = pe->getPattern();
    const auto* rr = pt->getAs<RValueReferenceType>();
    return rr != nullptr && !rr->getPointeeType().hasQualifiers() &&
           rr->getPointeeType()->getAs<TemplateTypeParmType>() != nullptr;
  }

  // STN-25: en forwarding-referens i std har instansens typ (U&& med U = T&
  // blir T&) och kan skriva (std::ranges::sort(R&&), std::invoke), utom i en
  // std-konstruktor (den bygger sitt objekt av argumentet: en kopia av ett
  // lvalue, eller en vy som lånemodellen följer) och där std.txt säger att
  // funktionen bara läser (reads/access).
  Mode paramMode(const FunctionDecl& callee, unsigned i) const {
    if (i >= callee.getNumParams()) return Mode::value;  // C-variadiskt
    const auto* ref = callee.getParamDecl(i)->getType()->getAs<ReferenceType>();
    if (ref == nullptr) return Mode::value;
    if (ref->getPointeeType().isConstQualified()) return Mode::constRef;
    // P-d: en std-konstruktor bygger *this av sitt forwarding-argument (en
    // kopia, eller en vy som lånemodellen följer): bibliotekets egen effekt.
    // Användarkod som konstruktorn når (T(U&), U::operator T()) kan skriva
    // argumentet, och den avgör: då är det en skrivning.
    // std::make_unique<T>(args...) bygger T av argumenten på samma sätt.
    if (isTrustedForwarding(callee, i) &&
        (isa<CXXConstructorDecl>(callee) || callee.getQualifiedNameAsString() == "std::make_unique") &&
        !userCodeMayWrite(callee, ref->getPointeeType()))
      return Mode::constRef;
    return Mode::mutRef;
  }

  // Dela upp ett anrop. Bara rena funktionsanrop, medlemsanrop och
  // operatoranrop; övriga subklasser av CallExpr underkänns. Callee-uttrycket
  // (DeclRefExpr + FunctionToPointerDecay, eller MemberExpr) granskas inte;
  // bara objekt och argument.
  std::expected<CallParts, std::string> callParts(const Expr* e) const {
    auto parts = callPartsOf(e);
    if (parts) parts->call = e;
    return parts;
  }

  std::expected<CallParts, std::string> callPartsOf(const Expr* e) const {
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e)) {
      const CXXMethodDecl* md = mc->getMethodDecl();
      const auto* callee = dyn_cast<MemberExpr>(mc->getCallee()->IgnoreParens());
      if (md == nullptr || callee == nullptr) return std::unexpected("indirect member call");
      CallParts parts{md, sharedOwnerObject(callee->getBase()), callee->isArrow(), objectMode(*md, e),
                      argList(mc->arguments())};
      parts.dispatch = isDispatch(*mc, *md, callee->getBase());
      return parts;
    }
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e)) {
      const FunctionDecl* callee = oc->getDirectCallee();
      if (callee == nullptr)
        return std::unexpected(std::string("unsupported operator call: ") +
                               getOperatorSpelling(oc->getOperator()));
      std::vector<const Expr*> all = argList(oc->arguments());
      // Medlemsoperator: argument 0 är objektet.
      if (const auto* md = dyn_cast<CXXMethodDecl>(callee); md != nullptr && !md->isStatic()) {
        const Expr* object = sharedOwnerObject(all.front());
        all.erase(all.begin());
        CallParts parts{md, object, false, objectMode(*md, e), all};
        parts.dispatch = isDispatch(*oc, *md, object);
        return parts;
      }
      // STN-164: C++23 `static operator()`/`operator[]`: argument 0 är ändå
      // objektet. Det utvärderas och granskas som en läsning, som en statisk
      // metod genom ett objekt; parametrarna börjar efter det (granskning 2026-12-04, L3).
      if (const auto* md = dyn_cast<CXXMethodDecl>(callee); md != nullptr && md->isStatic() && !all.empty()) {
        const Expr* object = all.front();
        all.erase(all.begin());
        return CallParts{callee, object, false, Mode::constRef, all};
      }
      return CallParts{callee, nullptr, false, Mode::value, all};
    }
    if (e->getStmtClass() == Stmt::CallExprClass) {
      const auto* c = llvm::cast<CallExpr>(e);
      const FunctionDecl* callee = c->getDirectCallee();
      if (callee == nullptr) return std::unexpected("indirect call");
      // En statisk metod genom ett objekt (`Version{++counter}.format()`,
      // `p->make()`): objektuttrycket utvärderas ändå ([expr.ref]) och
      // granskas som en läsning.
      if (const auto* me = dyn_cast<MemberExpr>(c->getCallee()->IgnoreParenImpCasts()))
        return CallParts{callee, me->getBase(), me->isArrow(), Mode::constRef, argList(c->arguments())};
      return CallParts{callee, nullptr, false, Mode::value, argList(c->arguments())};
    }
    // a user-defined literal calls its literal operator with the
    // literal's value (or characters) as arguments.
    if (const auto* udl = dyn_cast<UserDefinedLiteral>(e)) {
      const FunctionDecl* callee = udl->getDirectCallee();
      if (callee == nullptr) return std::unexpected("indirect call");
      return CallParts{callee, nullptr, false, Mode::value, argList(udl->arguments())};
    }
    return std::unexpected(std::string("not a call: ") + e->getStmtClassName());
  }

  // emplace/emplace_back/emplace_front i std::vector, deque, list eller
  // forward_list med std::string (basic_string<char>) som element.
  static bool emplacesString(const CallParts& c) {
    const auto* md = dyn_cast<CXXMethodDecl>(c.callee);
    if (md == nullptr || !inSystemHeader(*md) || md->getIdentifier() == nullptr) return false;
    std::string name = md->getName().str();
    if (name != "emplace" && name != "emplace_back" && name != "emplace_front") return false;
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(md->getParent());
    if (spec == nullptr || spec->getTemplateArgs().size() == 0) return false;
    std::string container = spec->getSpecializedTemplate()->getQualifiedNameAsString();
    if (container != "std::vector" && container != "std::deque" && container != "std::list" &&
        container != "std::forward_list")
      return false;
    const TemplateArgument& a = spec->getTemplateArgs()[0];
    if (a.getKind() != TemplateArgument::Type) return false;
    const auto* str = dyn_cast_or_null<ClassTemplateSpecializationDecl>(a.getAsType()->getAsCXXRecordDecl());
    return str != nullptr && str->getSpecializedTemplate()->getQualifiedNameAsString() == "std::basic_string" &&
           str->getTemplateArgs()[0].getAsType()->isCharType();
  }

  // Argument i är en strängliteral till en `const char*`-parameter
  // (StringLiteralArg.hpp): konstant data, ingen användning av något.
  static bool literalArg(const CallParts& c, unsigned i) {
    // STN-170: `stdout`/`stderr` och literaler till std::format och dess
    // syskon (formatArguments har prövat dem).
    if (formatOutput(*c.callee) && i < c.args.size() &&
        (standardFile(c.args[i]) ||
         (i == 0 && c.callee->getNumParams() > 0 && isOutputStreamRef(c.callee->getParamDecl(0)->getType()) &&
          (!standardStream(c.args[i]).empty() || !streamParameter(c.args[i]).empty())) ||
         literalChoice(c.args[i])))
      return true;
    if (i >= c.callee->getNumParams()) return false;
    if (stringLiteralArg(c.args[i], c.callee->getParamDecl(i)->getType()) != nullptr) return true;
    // std::pair vidarebefordrar ofta literalen som const char(&)[N].
    // Godta det för en ägd std::string, med parkonstruktorn som antagande.
    const auto* literal = dyn_cast<StringLiteral>(c.args[i]->IgnoreParenImpCasts());
    // Samma sak för emplace i en sekvensbehållare av std::string
    // (`v.emplace_back("abc")`): elementet blir en egen kopia av texten.
    if (literal != nullptr && literal->isOrdinary() && emplacesString(c)) return true;
    // STN-174: std::filesystem::path kopierar texten till egen lagring
    // (`path p("a")`, `p /= "b"`, `p.replace_extension(".txt")`).
    if (literal != nullptr && literal->isOrdinary() && inSystemHeader(*c.callee))
      if (const auto* md = dyn_cast<CXXMethodDecl>(c.callee))
        if (std::string cls = md->getParent()->getQualifiedNameAsString();
            cls == "std::filesystem::path" || cls == "std::filesystem::__cxx11::path")
          return true;
    const auto* ctor = dyn_cast<CXXConstructorDecl>(c.callee);
    // STN-29 (d): `std::unexpected("text")` (E = const char*, en pekare till
    // literalens statiska text) och `std::unexpected<std::string>("text")`
    // (en egen kopia). Felvärdet i std::expected<T, std::string> blir sedan
    // en kopia av texten.
    if (literal != nullptr && literal->isOrdinary() && ctor != nullptr && i == 0 && inSystemHeader(*ctor) &&
        trustName(*ctor) == "std::unexpected::unexpected")
      if (const auto* u = dyn_cast<ClassTemplateSpecializationDecl>(ctor->getParent());
          u != nullptr && u->getTemplateArgs().size() == 1 && u->getTemplateArgs()[0].getKind() == TemplateArgument::Type) {
        QualType e = u->getTemplateArgs()[0].getAsType();
        if (e->isPointerType() && e->getPointeeType().isConstQualified() && e->getPointeeType()->isCharType())
          return true;
        const auto* str = dyn_cast_or_null<ClassTemplateSpecializationDecl>(e->getAsCXXRecordDecl());
        if (str != nullptr && str->getSpecializedTemplate()->getQualifiedNameAsString() == "std::basic_string" &&
            str->getTemplateArgs()[0].getAsType()->isCharType())
          return true;
      }
    if (literal == nullptr || !literal->isOrdinary() || ctor == nullptr || i >= 2 ||
        trustName(*ctor) != "std::pair::pair" || !inSystemHeader(*ctor))
      return false;
    const auto* pair = dyn_cast<ClassTemplateSpecializationDecl>(ctor->getParent());
    if (pair == nullptr) return false;
    const auto* str = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
        pair->getTemplateArgs()[i].getAsType()->getAsCXXRecordDecl());
    return str != nullptr && str->getSpecializedTemplate()->getQualifiedNameAsString() == "std::basic_string" &&
           str->getTemplateArgs()[0].getAsType()->isCharType();
  }

  // STN-172: målet för ett observerande pekarfält f med icke-const
  // mål, i `o.f->m(...)`, `(*o.f).m(...)`, `this->f->x`: en okänd plats
  // utanför objektet. Vägen har fältet som rot (öppen): skrivningar genom
  // samma fält överlappar varandra, oavsett objekt. Om något annat når samma
  // mål avgör lånemodellen (G2/G3).
  std::optional<Path> pointerTargetPath(const Expr* e, bool arrow) const {
    e = stripNoOp(e);
    if (!arrow) {
      const auto* u = dyn_cast<UnaryOperator>(e);
      if (u == nullptr || u->getOpcode() != UO_Deref) return std::nullopt;
      e = stripNoOp(u->getSubExpr());
    }
    const auto* read = dyn_cast<ImplicitCastExpr>(e);
    if (read == nullptr || read->getCastKind() != CK_LValueToRValue) return std::nullopt;
    const auto* m = dyn_cast<MemberExpr>(stripNoOp(read->getSubExpr()));
    const auto* f = m != nullptr ? dyn_cast<FieldDecl>(m->getMemberDecl()) : nullptr;
    if (f == nullptr || !f->getType()->isPointerType() || f->getType()->getPointeeType().isConstQualified())
      return std::nullopt;
    const auto* rd = dyn_cast<CXXRecordDecl>(f->getParent());
    if (rd == nullptr || types_.owning().owning(f) || types_.whyNotObservingField(*f, *rd)) return std::nullopt;
    return Path{f, {}, "*" + f->getNameAsString(), true};
  }

  // STN-106 f: objektet i f->m(...) eller (*f).m(...), där f är ett ägande
  // fält i *this: det f äger, en okänd del av *this (som *o för en unique_ptr).
  std::optional<Path> owningObjectPath(const Expr* e, bool arrow) const {
    e = stripNoOp(e);
    if (!arrow) {
      const auto* u = dyn_cast<UnaryOperator>(e);
      if (u == nullptr || u->getOpcode() != UO_Deref) return std::nullopt;
      e = stripNoOp(u->getSubExpr());
    }
    const auto* read = dyn_cast<ImplicitCastExpr>(e);
    if (read == nullptr || read->getCastKind() != CK_LValueToRValue) return std::nullopt;
    const auto* m = dyn_cast<MemberExpr>(stripNoOp(read->getSubExpr()));
    const auto* f = m != nullptr ? dyn_cast<FieldDecl>(m->getMemberDecl()) : nullptr;
    if (f == nullptr || !isa<CXXThisExpr>(m->getBase()->IgnoreParenImpCasts()) || !types_.owning().owning(f))
      return std::nullopt;
    return Path{nullptr, {f}, "*" + f->getNameAsString(), true};
  }

  std::vector<Use> usesOf(const CallParts& c) const {
    std::vector<Use> uses;
    if (c.object != nullptr) {
      std::optional<Path> p = owningObjectPath(c.object, c.arrow);
      if (!p) p = pointerTargetPath(c.object, c.arrow);
      uses.push_back({c.object, c.objectMode, p});
    }
    for (unsigned i = 0; i < c.args.size(); ++i) {
      if (literalArg(c, i)) continue;
      // std::begin(v) som v.begin() (STN-78): det fria anropets behållare läses.
      // std::ranges::begin(v) likewise (the object is the
      // customization point object, the range its first argument).
      bool freeForm = c.object == nullptr || (isa_and_nonnull<CXXOperatorCallExpr>(c.call) &&
                                              llvm::cast<CXXOperatorCallExpr>(c.call)->getOperator() == OO_Call);
      Mode m = i == 0 && freeForm && c.call != nullptr && readCalls_.contains(c.call)
                   ? Mode::constRef
                   : paramMode(*c.callee, i);
      // STN-170: std::format and the print functions take their arguments as
      // Args&&, but format a value that std's own formatter handles (a scalar,
      // a string) by reading it: `std::cout << std::format("{}", x) << '\n'`.
      if (m == Mode::mutRef && formatOutput(*c.callee) && formattable(c.args[i])) m = Mode::constRef;
      // STN-190: std::async copies an lvalue argument (decay-copy in the
      // calling thread, [futures.async]/3.1) and never writes it; an xvalue
      // (std::move) is moved from, which STN-57 checks.
      if (m == Mode::mutRef && trustName(*c.callee) == "std::async" && c.args[i]->isLValue()) m = Mode::constRef;
      uses.push_back({c.args[i], m});
    }
    return uses;
  }

  // std::move(x): x (en väg) ska börja i en lokal variabel eller en
  // värdeparameter, och roten får inte vara levande efter anropet: efter en
  // move är värdet giltigt men ospecificerat, och ingen får läsa det.
  Reason movedFrom(const Expr* call, const Expr* arg) {
    std::optional<Path> p = pathOf(arg);
    // STN-90: en flyttad std::unique_ptr är tom ([unique.ptr.single.ctor],
    // [unique.ptr.single.asgn]: u.get() == nullptr), och lånemodellen följer
    // tomheten (STN-89). Vilken väg som helst får flyttas och användas efteråt;
    // i samma fullständiga uttryck får ingen överlappande väg förekomma.
    // STN-108: en klass med bara ägande fält, som en unique_ptr: lånemodellen
    // följer tomheten genom klassens flyttkonstruktor och flyttilldelning.
    if (p && (isUniquePtrType(arg->getType()) || types_.owning().ownerOnly(arg->getType()))) {
      noteWrite(*p);
      markWrite(arg);  // v[0], v.front(): skrivningen är flytten, som i `v[0] = x`
      if (auto r = sameExpression(call, *p, true)) return r;
      return expr(arg);
    }
    const auto* root = p ? dyn_cast_or_null<VarDecl>(p->root) : nullptr;
    const auto* parm = dyn_cast_or_null<ParmVarDecl>(root);
    bool moveSource = parm != nullptr && TypeRules::isMoveSource(*parm);  // STN-72: rhs.x i T(T&& rhs)
    if (root == nullptr || (root->getType()->isReferenceType() && !moveSource) || !root->hasLocalStorage())
      return std::string("std::move of something other than a local variable or value parameter");
    noteWrite(*p);
    // STN-100: för en väg (bara fält) räcker att inget överlappande förekommer.
    bool pathMove = !p->fields.empty() && !p->open;
    if (auto r = sameExpression(call, *p, moveSource || pathMove)) return r;
    if (moveSource) {
      if (auto r = movedFromSource(call, arg, *p, *parm)) return r;
      return expr(arg);
    }
    // STN-102: destruktorerna som körs när roten dör ser det flyttade fältet.
    if (auto r = destructorsMayRead(*p, root->getType())) return r;
    auto it = liveAfter_.find(call);
    if (it == liveAfter_.end())
      return "cannot tell whether '" + root->getNameAsString() + "' is used after std::move";
    bool live = it->second.contains(root);
    const VarDecl* liveRef = nullptr;
    for (const auto& [var, path] : refs_)  // en referens in i roten som används efteråt
      if (path.root == root && it->second.contains(var)) liveRef = var;
    // STN-96: lambdor som fångar roten med referens räknas inte av
    // LiveVariables; sökningen nedan ser anropen av dem.
    if (!live && liveRef == nullptr && !capturedByReference(root)) return expr(arg);
    if (p->open) {  // v[i].f: vilket element är okänt, roten ska vara död
      if (live) return "'" + root->getNameAsString() + "' is used after std::move(" + p->text + ")";
      if (liveRef != nullptr) return "'" + liveRef->getNameAsString() + "' is used after std::move(" + p->text + ")";
    }
    if (auto r = usedAfterMove(call, *p)) return r;
    return expr(arg);
  }

  // STN-96: finns en lokal lambda som fångar v med referens?
  bool capturedByReference(const VarDecl* v) const {
    if (moveFunction_ == nullptr || !moveFunction_->hasBody()) return false;
    bool found = false;
    std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
      if (s == nullptr || found) return;
      if (const auto* l = dyn_cast<LambdaExpr>(s))
        for (const LambdaCapture& c : l->captures())
          if (c.capturesVariable() && c.getCaptureKind() == LCK_ByRef && c.getCapturedVar() == v) found = true;
      for (const Stmt* c : s->children()) walk(c);
    };
    walk(moveFunction_->getBody());
    return found;
  }

  // En lokal variabel vars typ är en lambda som fångar root med referens:
  // att använda den (anropa, kopiera) använder root.
  bool closureOf(const ValueDecl* d, const Decl* root) const {
    const auto* vd = dyn_cast<VarDecl>(d);
    const CXXRecordDecl* rd = vd ? vd->getType().getNonReferenceType()->getAsCXXRecordDecl() : nullptr;
    if (rd == nullptr || !rd->isLambda()) return false;
    for (const LambdaCapture& c : rd->captures())
      if (c.capturesVariable() && c.getCaptureKind() == LCK_ByRef && c.getCapturedVar() == root) return true;
    return false;
  }

  const CFG* moveCfg() {
    if (moveCfg_ != nullptr || moveFunction_ == nullptr || !moveFunction_->hasBody()) return moveCfg_;
    moveCfgManager_ = std::make_unique<AnalysisDeclContextManager>(const_cast<ASTContext&>(types_.context()));
    moveCfgManager_->getCFGBuildOptions().setAllAlwaysAdd();
    moveCfgManager_->getCFGBuildOptions().AddInitializers = true;
    AnalysisDeclContext* ac = moveCfgManager_->getContext(moveFunction_);
    if (ac == nullptr || ac->getCFG() == nullptr) return nullptr;
    prepareCfg(*ac->getCFG());
    moveCfg_ = ac->getCFG();
    moveTries_ = tryPaths(*moveCfg_);
    return moveCfg_;
  }

  // STN-96: std::move(p) där roten lever vidare. Från flytten framåt i CFG:n
  // (alla vägar) får ingen väg som överlappar p förekomma (p, något i p, ett
  // objekt som rymmer p, en referens eller lambda som når dem) förrän p eller
  // något som rymmer p tilldelas helt, eller roten deklareras på nytt. Når
  // sökningen flytten igen är den i en loop utan ny tilldelning.
  Reason usedAfterMove(const Expr* call, const Path& moved) {
    const auto* root = cast<VarDecl>(moved.root);
    const std::string what = "std::move(" + moved.text + ")";
    const CFG* cfg = moveCfg();
    if (cfg == nullptr) return "cannot tell whether '" + root->getNameAsString() + "' is used after std::move";
    std::set<const DeclRefExpr*> own;
    std::function<void(const Stmt*)> mark = [&](const Stmt* s) {
      if (s == nullptr) return;
      if (const auto* dr = dyn_cast<DeclRefExpr>(s)) own.insert(dr);
      for (const Stmt* c : s->children()) mark(c);
    };
    mark(call);
    std::vector<std::pair<const CFGBlock*, unsigned>> todo;
    for (const CFGBlock* b : *cfg)
      for (unsigned i = 0; i < b->size(); ++i)
        if (auto cs = (*b)[i].getAs<CFGStmt>(); cs && cs->getStmt() == call) todo.push_back({b, i + 1});
    if (todo.empty()) return "cannot tell whether '" + root->getNameAsString() + "' is used after std::move";
    std::map<const DeclRefExpr*, bool> seen;  // true = tilldelning som avslutar sökningen
    std::set<const CFGBlock*> visited;
    while (!todo.empty()) {
      auto [b, i] = todo.back();
      todo.pop_back();
      bool stop = false;
      for (; i < b->size() && !stop; ++i) {
        const Stmt* s = nullptr;
        if (auto cs = (*b)[i].getAs<CFGStmt>()) s = cs->getStmt();
        else if (auto ci = (*b)[i].getAs<CFGInitializer>()) s = ci->getInitializer()->getInit();
        if (s == nullptr) continue;
        // STN-175: ett undantag före satsen går till hanteraren med p flyttad.
        if (const auto* ds = moveTries_.dispatches(s))
          for (const CFGBlock* d : *ds)
            if (visited.insert(d).second) todo.push_back({d, 0});
        if (s == call) return what + " in a loop";
        if (const auto* ds = dyn_cast<DeclStmt>(s); ds != nullptr && llvm::is_contained(ds->decls(), root)) {
          stop = true;  // en ny variabel (loopkroppen)
          break;
        }
        if (auto r = usesAfterMove(s, moved, own, seen, stop)) return r;
      }
      if (stop) continue;
      for (const CFGBlock::AdjacentBlock& succ : b->succs())
        if (const CFGBlock* n = succ.getReachableBlock(); n != nullptr && visited.insert(n).second)
          todo.push_back({n, 0});
    }
    return std::nullopt;
  }

  // STN-102: för varje typ som rymmer den flyttade vägen (roten, sedan fälten)
  // och dess baser: en egen destruktor får inte kunna läsa resten av vägen.
  Reason destructorsMayRead(const Path& moved, QualType rootType) const {
    const std::string what = "std::move(" + moved.text + ")";
    for (std::size_t i = 0; i < moved.fields.size(); ++i) {
      // Typen längs vägen, och klassen som äger fältet: efter ett index
      // (v[0].namn) är typen behållaren, men elementets destruktor körs också.
      QualType t = i == 0 ? rootType : moved.fields[i - 1]->getType();
      std::vector<const FieldDecl*> rest(moved.fields.begin() + static_cast<std::ptrdiff_t>(i), moved.fields.end());
      std::vector<const CXXRecordDecl*> todo;
      const CXXRecordDecl* owners[] = {t.getNonReferenceType()->getAsCXXRecordDecl(), dyn_cast<CXXRecordDecl>(moved.fields[i]->getParent())};
      for (const CXXRecordDecl* rd : owners)
        if (rd != nullptr && rd->hasDefinition()) todo.push_back(rd->getDefinition());
      if (todo.empty()) continue;
      const CXXRecordDecl* rd = todo.front();
      while (!todo.empty()) {
        const CXXRecordDecl* r = todo.back();
        todo.pop_back();
        if (const CXXDestructorDecl* d = r->getDestructor(); d != nullptr && d->isUserProvided() && mayRead(*d, rest))
          return what + " out of " + recordName(*rd->getDefinition()) + ", whose destructor may read it";
        for (const CXXBaseSpecifier& b : r->bases())
          if (const CXXRecordDecl* base = b.getType()->getAsCXXRecordDecl(); base && base->hasDefinition())
            todo.push_back(base->getDefinition());
      }
    }
    return std::nullopt;
  }

  // Kan destruktorn d läsa vägen `rest` i *this? Varje `this` ska vara basen i
  // en kedja av fält som inte överlappar rest (den ena ett prefix av den
  // andra), eller objektet i ett anrop av en icke-virtuell metod vars kropp i
  // sin tur uppfyller detta (rekursivt, samma objekt). Annan användning av this
  // (*this som argument, en virtuell metod, en lambda som fångar this) och en
  // funktion utan kropp räknas som läsning.
  bool mayRead(const CXXDestructorDecl& d, const std::vector<const FieldDecl*>& rest) const {
    std::set<const FunctionDecl*> seen;
    return bodyMayRead(d, rest, seen);
  }

  bool bodyMayRead(const FunctionDecl& f, const std::vector<const FieldDecl*>& rest,
                   std::set<const FunctionDecl*>& seen) const {
    const FunctionDecl* def = nullptr;
    if (!f.hasBody(def) || def->getBody() == nullptr) return true;
    if (!seen.insert(def).second) return false;  // redan granskad (rekursion)
    auto& ctx = const_cast<ASTContext&>(types_.context());
    bool found = false;
    std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
      if (s == nullptr || found) return;
      if (isa<CXXThisExpr>(s)) {
        std::vector<const FieldDecl*> chain;
        const Stmt* cur = s;
        const MemberExpr* method = nullptr;
        for (;;) {
          auto parents = ctx.getParents(*cur);
          const Stmt* up = parents.size() == 1 ? parents[0].get<Stmt>() : nullptr;
          if (const auto* ic = dyn_cast_or_null<ImplicitCastExpr>(up);
              ic != nullptr && (ic->getCastKind() == CK_UncheckedDerivedToBase || ic->getCastKind() == CK_DerivedToBase ||
                                ic->getCastKind() == CK_NoOp)) {
            cur = up;
            continue;
          }
          const auto* me = dyn_cast_or_null<MemberExpr>(up);
          if (me != nullptr && chain.empty() && isa<CXXMethodDecl>(me->getMemberDecl())) method = me;
          const auto* fd = me ? dyn_cast<FieldDecl>(me->getMemberDecl()) : nullptr;
          if (fd == nullptr) break;
          chain.push_back(fd);
          cur = up;
        }
        if (chain.empty()) {
          // this->g(...): g:s kropp granskas mot samma väg; argumenten granskas
          // som vanliga deluttryck av anropet.
          const auto* md = method ? dyn_cast<CXXMethodDecl>(method->getMemberDecl()) : nullptr;
          const CXXMemberCallExpr* call = nullptr;
          if (method != nullptr)
            if (auto up = ctx.getParents(*method); up.size() == 1) call = up[0].get<CXXMemberCallExpr>();
          if (md == nullptr || call == nullptr || call->getCallee()->IgnoreParens() != method || md->isVirtual() ||
              bodyMayRead(*md, rest, seen))
            found = true;
          return;
        }
        std::size_t n = std::min(chain.size(), rest.size());
        found = std::equal(chain.begin(), chain.begin() + static_cast<std::ptrdiff_t>(n), rest.begin());
        return;
      }
      for (const Stmt* c : s->children()) walk(c);
    };
    walk(def->getBody());
    return found;
  }

  // Förekomster i s av vägar som överlappar den flyttade. `stop` sätts vid en
  // tilldelning till den flyttade vägen eller något som rymmer den.
  Reason usesAfterMove(const Stmt* s, const Path& moved, const std::set<const DeclRefExpr*>& own,
                       std::map<const DeclRefExpr*, bool>& seen, bool& stop) {
    Reason found;
    std::function<void(const Stmt*)> walk = [&](const Stmt* x) {
      if (x == nullptr || found || stop) return;
      if (const auto* dr = dyn_cast<DeclRefExpr>(x); dr != nullptr && !own.contains(dr)) {
        if (auto it = seen.find(dr); it != seen.end()) {
          if (it->second) stop = true;
          return;
        }
        bool kill = false;
        found = useAfterMove(dr, moved, own, kill);
        seen[dr] = kill;
        if (kill) stop = true;
        return;
      }
      if (const auto* l = dyn_cast<LambdaExpr>(x)) walk(l->getBody());
      for (const Stmt* c : x->children()) walk(c);
    };
    walk(s);
    return found;
  }

  Reason useAfterMove(const DeclRefExpr* dr, const Path& moved, const std::set<const DeclRefExpr*>& own, bool& kill) {
    const std::string what = "std::move(" + moved.text + ")";
    const ValueDecl* d = dr->getDecl();
    if (closureOf(d, moved.root)) return "'" + d->getNameAsString() + "' is used after " + what;
    bool relevant = d == moved.root;
    if (const auto* vd = dyn_cast<VarDecl>(d))
      if (auto it = refs_.find(vd); it != refs_.end() && it->second.root == moved.root) relevant = true;
    if (const auto* bd = dyn_cast<BindingDecl>(d)) {
      if (auto it = bindingPaths_.find(bd); it != bindingPaths_.end()) {
        relevant = relevant || it->second.root == moved.root;
      } else if (const auto* dd = dyn_cast_or_null<VarDecl>(bd->getDecomposedDecl())) {
        auto ref = refs_.find(dd);
        relevant = relevant || dd == moved.root || (ref != refs_.end() && ref->second.root == moved.root);
      }
    }
    if (!relevant) return std::nullopt;
    const Expr* top = largestPath(dr);
    std::optional<Path> q = pathOf(top);
    if (!q) return "'" + d->getNameAsString() + "' is used after " + what;
    // v[i].f: vilket element är okänt, så varje väg i roten överlappar.
    if (!moved.open && !q->overlaps(moved)) return std::nullopt;
    bool whole = !q->open && (moved.open ? q->fields.empty() : q->fields.size() <= moved.fields.size());
    if (const CXXMemberCallExpr* reset = whole ? resetCall(top) : nullptr) {  // STN-101: clear(), assign(...)
      std::map<const DeclRefExpr*, bool> inner;
      bool ignored = false;
      for (const Expr* a : reset->arguments())
        if (auto r = usesAfterMove(a, moved, own, inner, ignored)) return r;
      kill = true;
      return std::nullopt;
    }
    if (const Expr* rhs = whole ? assignedFrom(top) : nullptr) {
      std::map<const DeclRefExpr*, bool> inner;
      bool ignored = false;
      if (auto r = usesAfterMove(rhs, moved, own, inner, ignored)) return r;
      kill = true;
      return std::nullopt;
    }
    return "'" + q->text + "' is used after " + what;
  }

  // STN-101: är e objektet i ett anrop som std.txt märker `resets`? Då anropet.
  const CXXMemberCallExpr* resetCall(const Expr* e) const {
    auto& ctx = const_cast<ASTContext&>(types_.context());
    auto parents = ctx.getParents(*e);
    const auto* me = parents.size() == 1 ? parents[0].get<MemberExpr>() : nullptr;
    if (me == nullptr || stripNoOp(me->getBase()) != e) return nullptr;
    auto up = ctx.getParents(*me);
    const auto* mc = up.size() == 1 ? up[0].get<CXXMemberCallExpr>() : nullptr;
    const CXXMethodDecl* md = mc ? mc->getMethodDecl() : nullptr;
    return md != nullptr && types_.libraryResets(*md) ? mc : nullptr;
  }

  // Är e målet för en hel tilldelning (`e = x`: inbyggd, eller operator= som
  // är implicit/defaulted eller från std)? Då högerledet, annars nullptr.
  const Expr* assignedFrom(const Expr* e) const {
    auto& ctx = const_cast<ASTContext&>(types_.context());
    auto parents = ctx.getParents(*e);
    const Expr* up = parents.size() == 1 ? parents[0].get<Expr>() : nullptr;
    if (const auto* bo = dyn_cast_or_null<BinaryOperator>(up);
        bo != nullptr && bo->getOpcode() == BO_Assign && stripNoOp(bo->getLHS()) == e)
      return bo->getRHS();
    const auto* oc = dyn_cast_or_null<CXXOperatorCallExpr>(up);
    if (oc == nullptr || oc->getOperator() != OO_Equal || oc->getNumArgs() != 2 || stripNoOp(oc->getArg(0)) != e)
      return nullptr;
    const auto* md = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
    if (md == nullptr) return nullptr;
    bool system = ctx.getSourceManager().isInSystemHeader(md->getLocation());
    if (!system && md->isUserProvided()) return nullptr;
    return oc->getArg(1);
  }

  // STN-57/72: ordningen mellan operander och argument är ospecificerad, så
  // varken källordningen (movedFromSource) eller CFG:n (liveAfter_) säger om
  // en annan förekomst i samma fullständiga uttryck körs före flytten
  // (`add(*p, take(std::move(p)))`, g++ räknar från höger). Där får roten inte
  // förekomma alls, direkt eller genom en lokal referens; för en flyttkälla
  // (STN-72) ingen väg som överlappar den flyttade.
  Reason sameExpression(const Expr* call, const Path& moved, bool source) {
    auto& ctx = const_cast<ASTContext&>(types_.context());
    const Stmt* top = call;
    for (;;) {
      auto parents = ctx.getParents(*top);
      const Expr* up = parents.size() == 1 ? parents[0].get<Expr>() : nullptr;
      if (up == nullptr) break;
      top = up;
    }
    std::optional<std::string> found;
    std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
      if (s == nullptr || s == call || found) return;
      if (const auto* dr = dyn_cast<DeclRefExpr>(s)) {
        if (dr->getDecl() == moved.root) {
          if (!source) {
            found = dr->getDecl()->getNameAsString();
            return;
          }
          std::optional<Path> p = pathOf(largestPath(dr));
          if (!p || p->overlaps(moved)) found = p ? p->text : dr->getDecl()->getNameAsString();
          return;
        }
        if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl()))
          if (auto it = refs_.find(vd); it != refs_.end() && it->second.root == moved.root) {
            found = vd->getNameAsString();
            return;
          }
      }
      for (const Stmt* c : s->children()) walk(c);
    };
    walk(top);
    if (found) return "'" + *found + "' is used in the same expression as std::move(" + moved.text + ")";
    return std::nullopt;
  }

  // Den största vägen från en DeclRefExpr: o.f.g, inte bara o.
  const Expr* largestPath(const DeclRefExpr* dr) const {
    auto& ctx = const_cast<ASTContext&>(types_.context());
    const Expr* top = dr;
    for (;;) {
      auto parents = ctx.getParents(*top);
      const Expr* up = parents.size() == 1 ? parents[0].get<Expr>() : nullptr;
      const auto* me = dyn_cast_or_null<MemberExpr>(up);
      const auto* cast = dyn_cast_or_null<ImplicitCastExpr>(up);
      if (isa_and_nonnull<ParenExpr>(up) || (cast != nullptr && cast->getCastKind() == CK_NoOp)) {
        top = up;
        continue;
      }
      if (me == nullptr || !isa<FieldDecl>(me->getMemberDecl())) break;
      top = up;
    }
    return top;
  }

  // STN-72: std::move(o.f) ur källan o i T(T&& o) / operator=(T&& o). Fält
  // för fält är idiomet (`a(std::move(o.a)), b(std::move(o.b))`), så här
  // gäller vägar och inte roten: ingen väg som överlappar o.f (o själv, o.f,
  // o.f.g) får förekomma efter flytten. Ordningen är utvärderingsordningen:
  // initierarna i konstruktorns ordning (deklarationsordningen), sedan
  // kroppen; inom en del källordningen. En flytt i en loop underkänns.
  Reason movedFromSource(const Expr* call, const Expr* arg, const Path& moved, const ParmVarDecl& source) {
    auto& ctx = const_cast<ASTContext&>(types_.context());
    for (const Stmt* cur = call;;) {
      auto parents = ctx.getParents(*cur);
      if (parents.empty()) break;
      const Stmt* up = parents[0].get<Stmt>();
      if (up == nullptr) break;
      if (isa<ForStmt, WhileStmt, DoStmt, CXXForRangeStmt>(up))
        return "std::move(" + moved.text + ") in a loop";
      cur = up;
    }
    const auto* fn = cast<FunctionDecl>(source.getDeclContext());
    const SourceManager& sm = ctx.getSourceManager();
    // (del, initierare, position, ordning). Inne i ett makro har alla
    // användningar samma position (där makrot står): ordningen i trädet
    // (satserna i makrot i tur och ordning) avgör då.
    using Key = std::tuple<int, unsigned, unsigned, unsigned>;
    struct Use { Key key; std::optional<Path> path; const DeclRefExpr* ref; };
    std::vector<Use> uses;
    unsigned order = 0;
    std::function<void(const Stmt*, int, unsigned)> collect = [&](const Stmt* s, int part, unsigned init) {
      if (s == nullptr) return;
      if (const auto* dr = dyn_cast<DeclRefExpr>(s); dr != nullptr && dr->getDecl() == &source) {
        const Expr* top = largestPath(dr);
        unsigned offset = sm.getFileOffset(sm.getExpansionLoc(dr->getBeginLoc()));
        uses.push_back({Key{part, init, offset, order++}, pathOf(top), dr});
      }
      for (const Stmt* c : s->children()) collect(c, part, init);
    };
    if (const auto* ctor = dyn_cast<CXXConstructorDecl>(fn)) {
      unsigned i = 0;
      for (const CXXCtorInitializer* in : ctor->inits()) collect(in->getInit(), 0, i++);
    }
    collect(fn->getBody(), 1, 0);
    const DeclRefExpr* own = nullptr;
    std::function<void(const Stmt*)> find = [&](const Stmt* s) {
      if (s == nullptr || own != nullptr) return;
      if (const auto* dr = dyn_cast<DeclRefExpr>(s); dr != nullptr && dr->getDecl() == &source) own = dr;
      for (const Stmt* c : s->children()) find(c);
    };
    find(arg);
    auto at = std::ranges::find_if(uses, [&](const Use& u) { return u.ref == own; });
    if (own == nullptr || at == uses.end())
      return "cannot tell whether '" + source.getNameAsString() + "' is used after std::move";
    for (const Use& u : uses) {
      if (u.ref == own || !(at->key < u.key)) continue;
      if (!u.path || u.path->overlaps(moved))
        return "'" + (u.path ? u.path->text : source.getNameAsString()) + "' is used after std::move(" +
               moved.text + ")";
    }
    return std::nullopt;
  }

  // Roten i en std::move bland argumenten får inte förekomma i ett annat
  // argument: ordningen mellan argumenten är ospecificerad.
  Reason moveOrder(const CallParts& c) {
    std::vector<const Expr*> all(c.args.begin(), c.args.end());
    if (c.object != nullptr) all.push_back(c.object);
    for (const Expr* a : all) {
      const Expr* m = moveArg(a);
      if (m == nullptr) continue;
      std::optional<Path> p = pathOf(m);
      if (!p || p->root == nullptr) continue;
      bool pathMove = !p->fields.empty() && !p->open;  // STN-100
      for (const Expr* other : all)
        if (other != a && (pathMove ? mentionsOverlapping(other, *p) : mentions(other, p->root)))
          return "'" + cast<NamedDecl>(p->root)->getNameAsString() + "' is used in the same call as std::move(" + p->text + ")";
    }
    return std::nullopt;
  }

  // STN-100: förekommer en väg som överlappar moved (eller en referens in i roten)?
  bool mentionsOverlapping(const Stmt* s, const Path& moved) const {
    if (s == nullptr) return false;
    if (const auto* dr = dyn_cast<DeclRefExpr>(s)) {
      if (dr->getDecl() == moved.root) {
        std::optional<Path> q = pathOf(largestPath(dr));
        return !q || q->overlaps(moved);
      }
      if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl()))
        if (auto it = refs_.find(vd); it != refs_.end() && it->second.root == moved.root) return true;
    }
    for (const Stmt* child : s->children())
      if (mentionsOverlapping(child, moved)) return true;
    return false;
  }

  bool mentions(const Stmt* s, const Decl* root) const {
    if (s == nullptr) return false;
    if (const auto* dr = dyn_cast<DeclRefExpr>(s)) {
      if (dr->getDecl() == root) return true;
      if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl()))
        if (auto it = refs_.find(vd); it != refs_.end() && it->second.root == root) return true;
    }
    for (const Stmt* child : s->children())
      if (mentions(child, root)) return true;
    return false;
  }

  // En initializer_list som argument till en betrodd std-funktion är en vy
  // av en temporär backing array som finns kvar under anropet. Granska
  // elementen utan att göra initializer_list till en värdetyp som får
  // sparas eller returneras (den är varken värde eller lånevärde).
  // STN-79: the name of a function, decayed to a pointer (`good`,
  // `::toupper`, `&good`); otherwise nullptr. Not a member function.
  static const FunctionDecl* functionName(const Expr* e) {
    e = e->IgnoreParens();
    if (const auto* ic = dyn_cast<ImplicitCastExpr>(e); ic != nullptr && ic->getCastKind() == CK_FunctionToPointerDecay)
      e = ic->getSubExpr()->IgnoreParens();
    else if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_AddrOf)
      e = u->getSubExpr()->IgnoreParens();
    else
      return nullptr;
    const auto* dr = dyn_cast<DeclRefExpr>(e);
    const auto* fd = dr != nullptr ? dyn_cast<FunctionDecl>(dr->getDecl()) : nullptr;
    if (fd == nullptr || (isa<CXXMethodDecl>(fd) && cast<CXXMethodDecl>(fd)->isInstance())) return nullptr;
    return fd;
  }

  Reason callArgument(const CallParts& c, unsigned i) {
    const Expr* argument = c.args[i];
    cStringArgument(*c.callee, i, argument);
    // STN-79: a function name handed to a std function that calls it
    // before it returns (count_if(b, e, is_even)) is a lambda without
    // captures that calls the function: the function is a callee. A pointer
    // in a variable or parameter is an indirect call and stays rejected.
    const FunctionDecl* named = functionName(argument);
    // STN-190: std::async takes F&&, which binds a function lvalue without
    // decay; asyncCall has checked the form.
    if (const auto* dr = dyn_cast<DeclRefExpr>(argument->IgnoreParens());
        named == nullptr && dr != nullptr && trustName(*c.callee) == "std::async")
      if (const auto* fd = dyn_cast<FunctionDecl>(dr->getDecl());
          fd != nullptr && !(isa<CXXMethodDecl>(fd) && cast<CXXMethodDecl>(fd)->isInstance()))
        named = fd;
    if (named != nullptr) {
      if (!inSystemHeader(*c.callee)) return std::string("function name as an argument of a user function");
      if (auto r = callsNow(*c.callee)) return r;
      // the std function calls it with arguments Stone does not see.
      if (effects_ != nullptr)
        for (unsigned j = 0; j < named->getNumParams(); ++j)
          if (constCharPointer(named->getParamDecl(j)->getType()))
            effects_->cStringCalls.push_back({usrOf(*named), j,
                                              "'" + displayName(*named) + "' is called by '" + displayName(*c.callee) +
                                                  "' with arguments Stone does not see"});
      return recordCallee(*named);
    }
    // STN-170 del 1: en lokal utström till en std::ostream&-parameter i egen
    // kod; den anropade har antagandet `output std::ostream&`.
    if (i < c.callee->getNumParams() && isOutputStreamRef(c.callee->getParamDecl(i)->getType()) &&
        !inSystemHeader(*c.callee) && !localStream(argument).empty())
      return std::nullopt;
    // STN-170, STN-171: std::cout, std::cerr or std::clog for a
    // std::ostream& parameter, std::cin or a local input stream for a
    // std::istream& parameter of the program's own function; the caller
    // carries the standard stream's assumption.
    if (i < c.callee->getNumParams() && !inSystemHeader(*c.callee)) {
      QualType pt = c.callee->getParamDecl(i)->getType();
      std::string standard = standardStream(argument);
      if (isOutputStreamRef(pt) && (standard == "std::cout" || standard == "std::cerr" || standard == "std::clog")) {
        callees_.emplace("output:" + standard, Callee{standard, "output " + standard, true, ""});
        return std::nullopt;
      }
      if (isInputStreamRef(pt) && inputStream(argument) == "std::cin") {
        callees_.emplace("input:std::cin", Callee{"std::cin", "input std::cin", true, ""});
        return std::nullopt;
      }
      if (isInputStreamRef(pt) && !localInStream(argument).empty()) {
        markWrite(argument);  // the callee reads from it: its position moves
        return std::nullopt;
      }
    }
    const Expr* init = argument->IgnoreImplicit();
    const auto* list = dyn_cast<CXXStdInitializerListExpr>(init);
    const auto* empty = dyn_cast<CXXConstructExpr>(init);
    bool emptyBraces = empty != nullptr && empty->isListInitialization() && empty->getNumArgs() == 0;
    if ((list == nullptr && !emptyBraces) || i >= c.callee->getNumParams() ||
        !inSystemHeader(*c.callee))
      return expr(argument);
    const auto* parameter = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
        c.callee->getParamDecl(i)->getType()->getAsCXXRecordDecl());
    if (parameter == nullptr ||
        parameter->getSpecializedTemplate()->getQualifiedNameAsString() != "std::initializer_list")
      return expr(argument);
    if (list == nullptr && inSystemHeader(*empty->getConstructor()) &&
        types_.context().hasSameUnqualifiedType(argument->getType(), c.callee->getParamDecl(i)->getType()))
      return std::nullopt;
    if (list == nullptr) return expr(argument);
    const Expr* backing = list->getSubExpr()->IgnoreImplicit();
    const auto* array = dyn_cast<InitListExpr>(backing);
    if (array == nullptr || !array->getType()->isConstantArrayType())
      return "unsupported initializer_list backing array";
    return args(array->inits());
  }

  // Ett anrop: callee registreras, objekt och argument granskas som rena
  // uttryck, och för referensargument gäller
  //  - ett T&-argument (som inte är en temporär) är en sidoeffekt: bara
  //    tillåtet där effectHere är satt,
  //  - det måste vara en väg (variabel/fält),
  //  - det får inte överlappa ett annat referensargument eller tilldelningsmålet,
  //  - det får inte ändra något som ett levande lån pekar in i.
  // STN-69: en rå pekare är ett lån i Stone, så en ägande smartpekare får
  // aldrig ta över den (eller lämna ifrån sig sin).
  // STN-69: unique_ptr<T> från unique_ptr<U> med en annan T (en bas): T:s
  // destruktor förstör sedan objektet, vilket bara är definierat när den är
  // virtuell ([expr.delete]/3; pork_unique_ptr_review, check_base_owner).
  static Reason convertingOwner(const CXXRecordDecl& target, llvm::ArrayRef<const Expr*> args) {
    auto element = [](const CXXRecordDecl* rd) -> std::optional<QualType> {
      const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rd);
      if (spec == nullptr || spec->getQualifiedNameAsString() != "std::unique_ptr" ||
          spec->getTemplateArgs().size() == 0 || spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
        return std::nullopt;
      return spec->getTemplateArgs()[0].getAsType().getCanonicalType().getUnqualifiedType();
    };
    std::optional<QualType> to = element(&target);
    if (!to) return std::nullopt;
    for (const Expr* a : args) {
      if (a == nullptr) continue;
      std::optional<QualType> from = element(a->getType().getNonReferenceType()->getAsCXXRecordDecl());
      if (!from || *from == *to) continue;
      const CXXRecordDecl* base = (*to)->getAsCXXRecordDecl();
      const CXXDestructorDecl* dtor = base != nullptr && base->hasDefinition() ? base->getDestructor() : nullptr;
      if (dtor != nullptr && dtor->isVirtual()) continue;
      PrintingPolicy pp(target.getASTContext().getLangOpts());
      pp.SuppressTagKeyword = true;
      return "moves a std::unique_ptr<" + from->getAsString(pp) + "> into a std::unique_ptr<" + to->getAsString(pp) +
             ">, whose destructor is not virtual (deleting it is undefined)";
    }
    return std::nullopt;
  }

  // STN-90: `std::unique_ptr<T> t{o.release()}` och `t.reset(o.release())`
  // lämnar över ägandet direkt, som en flytt: samma typ (pekare och
  // deleter), och pekaren passerar ingen annanstans.
  const CXXMemberCallExpr* handedOver(const CXXMethodDecl& md, const Expr* a) const {
    const auto* rc = dyn_cast<CXXMemberCallExpr>(a->IgnoreParenImpCasts());
    if (rc == nullptr || rc->getMethodDecl() == nullptr || rc->getMethodDecl()->getNameAsString() != "release")
      return nullptr;
    const CXXRecordDecl* from = rc->getMethodDecl()->getParent();
    if (from->getQualifiedNameAsString() != "std::unique_ptr") return nullptr;
    ASTContext& ctx = md.getASTContext();
    if (ctx.hasSameType(ctx.getCanonicalTagType(from), ctx.getCanonicalTagType(md.getParent()))) return rc;
    // into a std::unique_ptr<B> or std::shared_ptr<B> (also from a
    // std::unique_ptr<D>): see releasedInto.
    const auto* target = dyn_cast<ClassTemplateSpecializationDecl>(md.getParent());
    if (target == nullptr || target->getTemplateArgs().size() == 0 ||
        target->getTemplateArgs()[0].getKind() != TemplateArgument::Type || !releasedDefault(*from))
      return nullptr;
    std::string cls = target->getQualifiedNameAsString();
    bool unique = cls == "std::unique_ptr" && releasedDefault(*target);
    bool shared = cls == "std::shared_ptr" || cls == "std::__shared_ptr";
    if (!unique && !shared) return nullptr;
    return releasedInto(*from, target->getTemplateArgs()[0].getAsType()) ? rc : nullptr;
  }

  // STN-90: the object a std::unique_ptr<D> with std::default_delete
  // releases may be owned as a `to`: D itself, or a public unambiguous base
  // B of D with a virtual destructor (deleting it as a B is defined, as for
  // STN-90's moves between std::unique_ptr). An array only as itself.
  static bool releasedInto(const CXXRecordDecl& released, QualType to) {
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&released);
    if (spec == nullptr || spec->getTemplateArgs().size() == 0 ||
        spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
      return false;
    const ASTContext& ctx = released.getASTContext();
    QualType from = spec->getTemplateArgs()[0].getAsType().getCanonicalType().getUnqualifiedType();
    to = to.getCanonicalType().getUnqualifiedType();
    if (ctx.hasSameType(from, to)) return true;
    if (from->isArrayType() || to->isArrayType()) return false;
    const CXXRecordDecl* d = from->getAsCXXRecordDecl();
    const CXXRecordDecl* b = to->getAsCXXRecordDecl();
    if (d == nullptr || b == nullptr || !d->hasDefinition() || !b->hasDefinition()) return false;
    const CXXDestructorDecl* dtor = b->getDestructor();
    if (dtor == nullptr || !dtor->isVirtual()) return false;
    CXXBasePaths paths(/*FindAmbiguities=*/true, /*RecordPaths=*/true, /*DetectVirtual=*/false);
    if (!d->isDerivedFrom(b, paths)) return false;
    if (paths.isAmbiguous(ctx.getCanonicalTagType(b).getUnqualifiedType())) return false;
    for (const CXXBasePath& path : paths)
      for (const CXXBasePathElement& e : path)
        if (e.Base->getAccessSpecifier() != AS_public) return false;
    return true;
  }

  Reason ownershipTransfer(const CallParts& c) {
    const FunctionDecl& callee = *c.callee;
    const auto* md = dyn_cast<CXXMethodDecl>(&callee);
    if (!callee.getASTContext().getSourceManager().isInSystemHeader(callee.getLocation())) return std::nullopt;
    if (md == nullptr || (md->getParent()->getQualifiedNameAsString() != "std::unique_ptr" &&
                          md->getParent()->getQualifiedNameAsString() != "std::shared_ptr" &&
                          md->getParent()->getQualifiedNameAsString() != "std::__shared_ptr"))
      return ownershipThroughStd(c);
    std::string cls = md->getParent()->getQualifiedNameAsString();
    if (cls != "std::unique_ptr" && cls != "std::shared_ptr" && cls != "std::__shared_ptr") return std::nullopt;
    return ownerOwnTransfer(c, md, cls);
  }

  // std code that builds a std::unique_ptr<T> or std::shared_ptr<T>
  // inside its own templates from a T* argument (`v.emplace_back(&x)`,
  // `o.emplace(&x)`, `std::pair<std::unique_ptr<T>, int>(&x, 1)`,
  // `m.emplace(k, &x)`, `std::make_shared<std::unique_ptr<T>>(&x)`): a T*
  // argument of a std call whose class, result or template arguments hold an
  // owner of T takes ownership of a raw pointer as well.
  Reason ownershipThroughStd(const CallParts& c) {
    const FunctionDecl& callee = *c.callee;
    if (variantConversion(callee)) return std::nullopt;
    const ASTContext& ctx = callee.getASTContext();
    std::set<std::string> owned;
    std::set<const CXXRecordDecl*> seen;
    if (const auto* md = dyn_cast<CXXMethodDecl>(&callee))
      collectOwnerTypes(ctx.getCanonicalTagType(md->getParent()), ctx, owned, seen, false);
    collectOwnerTypes(callee.getReturnType(), ctx, owned, seen, false);
    if (const TemplateArgumentList* ta = callee.getTemplateSpecializationArgs()) {
      std::vector<QualType> types;
      appendTypeArguments(ta->asArray(), types);  // a pack too
      for (QualType t : types) collectOwnerTypes(t, ctx, owned, seen, false);
    }
    if (owned.empty()) return std::nullopt;
    for (unsigned i = 0; i < c.args.size(); ++i) {
      const Expr* a = c.args[i];
      if (a == nullptr || keptAsPointer(callee, i)) continue;
      for (const OwnedPointee& p : ownedPointees(a->getType(), ctx, owned)) {
        if (p.direct) {
          const Expr* x = a->IgnoreParenImpCasts();
          if (isa<CXXNullPtrLiteralExpr, GNUNullExpr, CXXScalarValueInitExpr, ImplicitValueInitExpr>(x)) continue;
          if (a->isNullPointerConstant(const_cast<ASTContext&>(ctx), Expr::NPC_ValueDependentIsNotNull)) continue;
          // STN-90: `o.release()` of a std::unique_ptr<T> straight into
          // std code that makes the owner of T hands the object over.
          if (const auto* rc = dyn_cast<CXXMemberCallExpr>(x);
              rc != nullptr && rc->getMethodDecl() != nullptr && rc->getMethodDecl()->getNameAsString() == "release" &&
              isUniquePtrType(ctx.getCanonicalTagType(rc->getMethodDecl()->getParent())) &&
              releasedDefault(*rc->getMethodDecl()->getParent()) &&
              releasedInto(*rc->getMethodDecl()->getParent(), p.to)) {
            handedOver_.insert(rc);
            continue;
          }
        }
        return "takes ownership of a raw pointer (std code makes an owner of it)";
      }
    }
    return std::nullopt;
  }

  // The released owner deletes with std::default_delete (a std::unique_ptr<T>).
  static bool releasedDefault(const CXXRecordDecl& rd) {
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&rd);
    if (spec == nullptr || spec->getTemplateArgs().size() < 2) return false;
    const TemplateArgument& d = spec->getTemplateArgs()[1];
    const CXXRecordDecl* del = d.getKind() == TemplateArgument::Type ? d.getAsType()->getAsCXXRecordDecl() : nullptr;
    return del != nullptr && del->getQualifiedNameAsString() == "std::default_delete";
  }

  Reason ownerOwnTransfer(const CallParts& c, const CXXMethodDecl* md, const std::string& cls) {
    const FunctionDecl& callee = *c.callee;
    if (md->getNameAsString() == "release") {
      if (c.call != nullptr && handedOver_.contains(stripNoOp(c.call))) return std::nullopt;
      return "releases ownership to a raw pointer";
    }
    if (cls == "std::unique_ptr" && (isa<CXXConstructorDecl>(md) || md->getOverloadedOperator() == OO_Equal))
      if (Reason r = convertingOwner(*md->getParent(), c.args)) return r;
    if (!isa<CXXConstructorDecl>(md) && md->getNameAsString() != "reset") return std::nullopt;
    for (const Expr* a : c.args) {
      if (a == nullptr || !a->getType()->isPointerType()) continue;
      const Expr* x = a->IgnoreParenImpCasts();
      if (const auto* d = dyn_cast<CXXDefaultArgExpr>(x)) x = d->getExpr()->IgnoreParenImpCasts();
      if (isa<CXXNullPtrLiteralExpr, GNUNullExpr, CXXScalarValueInitExpr, ImplicitValueInitExpr>(x)) continue;
      if (a->isNullPointerConstant(callee.getASTContext(), Expr::NPC_ValueDependentIsNotNull)) continue;
      if (cls == "std::unique_ptr" || cls == "std::shared_ptr" || cls == "std::__shared_ptr")
        if (const CXXMemberCallExpr* rc = handedOver(*md, a)) {
          handedOver_.insert(rc);
          continue;
        }
      return "takes ownership of a raw pointer";
    }
    return std::nullopt;
  }

  // STN-70: grunt const. En const-metod i en std-typ som ger en icke-const
  // T& eller T* (unique_ptr::operator*/->/get) släpper igenom skrivningar
  // genom ett const-objekt, som pork annars låter C++ stoppa. Genom ett
  // const-objekt godtas bara läsande användning av resultatet.
  Reason shallowConst(const CallParts& c) {
    const auto* md = dyn_cast<CXXMethodDecl>(c.callee);
    if (md == nullptr || !md->isConst() || c.object == nullptr || c.call == nullptr) return std::nullopt;
    // STN-173: en S-medlem i en egen vytyp ger åtkomst som S:s
    // (`const lib::Vector<int> w; w[0] = 2;` som med en const std::span<int>).
    bool viewMember = false;
    if (auto v = viewOf(*md->getParent(), types_.trust()); v && matchesViewMember(*md, *v)) viewMember = true;
    if (!viewMember && !md->getASTContext().getSourceManager().isInSystemHeader(md->getLocation())) return std::nullopt;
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
    if (shared)
      return "writable access through " + types_.typeName(ot.getUnqualifiedType()) +
             " in an object of shared ownership (only reads are allowed, STN-88)";
    if (!ot.isConstQualified())
      return "writable access through a view read from a const object (only reads are allowed)";
    return "writable access through a const " + types_.typeName(ot.getUnqualifiedType()) +
           " (its const is shallow; only reads are allowed)";
  }

  // e is a member (or an element of an array member) of the object
  // behind a std::shared_ptr: `p->m`, `(*p).m`, `p.get()->m`, nested.
  static bool sharedDeref(const Expr* e) {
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
  static bool throughSharedOwner(const Expr* e) {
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
  Reason sharedAccess(const CallParts& c) {
    const auto* md = dyn_cast<CXXMethodDecl>(c.callee);
    if (md == nullptr || !md->getASTContext().getSourceManager().isInSystemHeader(md->getLocation()))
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
    return "writes through shared ownership (" + types_.typeName(ot.getUnqualifiedType()) +
           ": other owners may read the object; only reads are allowed, STN-88)";
  }

  // T in std::shared_ptr<T>, std::weak_ptr<T> or std::unique_ptr<T> (cv kept).
  static QualType sharedElement(QualType t) {
    const auto* rd = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
        t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
    if (rd == nullptr || rd->getTemplateArgs().size() == 0 || rd->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
      return {};
    return rd->getTemplateArgs()[0].getAsType();
  }

  // STN-123: e är ett const-objekt (inte en temporär) av en skrivbar vytyp:
  // en const-referensparameter, ett fält genom const *this, en const lokal.
  // Typen för meddelandet, annars nullopt.
  std::optional<QualType> constView(const Expr* e) {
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
  bool readView(const Expr* e) const {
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
  bool becomesReadView(const VarDecl& v) {
    if (isa<ParmVarDecl, DecompositionDecl>(v) || !v.hasLocalStorage() || v.getType()->isReferenceType() ||
        v.getType().isConstQualified() || !types_.writableView(v.getType()))
      return false;
    // Bara en std-klass utan publika fält (iterator, span): allt genom den är
    // anrop, som granskas. Ett fält i en egen struct (`c.s[0] = 1`) vore det inte.
    const CXXRecordDecl* rd = v.getType()->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition() || !rd->getASTContext().getSourceManager().isInSystemHeader(rd->getLocation()))
      return false;
    for (const FieldDecl* f : rd->fields())
      if (f->getAccess() == AS_public) return false;
    readViews_.insert(&v);
    return true;
  }

  // STN-153: ett argument som kan köra kod: en klass med anropsoperator
  // (lambda, funktionsobjekt) eller en pekare/referens till funktion.
  static bool callable(const Expr* a) {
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
  bool readingParams(const std::vector<QualType>& params) const {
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
  bool readingLambda(const Expr* a) const {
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
  static bool stdComparisonObject(const CXXRecordDecl* rd, const std::vector<const FunctionDecl*>& ops) {
    static const std::set<std::string> names = {
        "std::less",        "std::greater",        "std::less_equal",        "std::greater_equal",
        "std::equal_to",    "std::not_equal_to",   "std::ranges::less",      "std::ranges::greater",
        "std::ranges::less_equal", "std::ranges::greater_equal", "std::ranges::equal_to",
        "std::ranges::not_equal_to", "std::compare_three_way"};
    if (!rd->getASTContext().getSourceManager().isInSystemHeader(rd->getLocation()) ||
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
  bool readingCallable(const Expr* a) const {
    if (readingLambda(a)) return true;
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
    if (rd->getASTContext().getSourceManager().isInSystemHeader(rd->getLocation())) return false;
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
  bool readingStdCall(const CallExpr& call, const FunctionDecl& f) const {
    if (!inSystemHeader(f) || !types_.libraryReads(f)) return false;
    unsigned first = isa<CXXOperatorCallExpr>(call) && isa<CXXMethodDecl>(f) ? 1 : 0;
    for (unsigned i = first; i < call.getNumArgs(); ++i)  // ett standardargument är std:s eget (std::identity)
      if (!isa<CXXDefaultArgExpr>(call.getArg(i)->IgnoreImplicit()) && callable(call.getArg(i)) &&
          !readingCallable(call.getArg(i)))
        return false;
    return true;
  }

  // STN-153: resultatet av en läsande std-funktion som fått en const vy (eller
  // en iterator ur en): en skrivbar vy ska användas som en, annat är läst.
  bool readingResultOk(const CallExpr& call) {
    return !types_.writableView(call.getType()) || readOnlyViewUse(&call);
  }

  // STN-123: en skrivbar vy (värde) ur ett const-objekt används bara läsande:
  // bunden till en const lokal, jämförd, konverterad till en typ som inte är
  // en skrivbar vy (span<const T>), objekt för en const-metod som inte ger
  // skrivåtkomst, eller argument till en egen funktion som tar den som const.
  bool readOnlyViewUse(const Expr* e) {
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
  Reason constPointerField(const MemberExpr& m) {
    const auto* f = dyn_cast<FieldDecl>(m.getMemberDecl());
    QualType t = m.getType();
    if (f == nullptr || f->getType().isConstQualified() || !t.isConstQualified() || !t->isPointerType()) return std::nullopt;
    QualType pointee = t->getPointeeType();
    if (pointee.isConstQualified() || pointee->isVoidType() || pointee->isFunctionType()) return std::nullopt;
    if (readOnlyPointerUse(&m)) return std::nullopt;
    return "write access through pointer field '" + f->getNameAsString() + "' of a const object (its const is " +
           "shallow; only reads are allowed)";
  }

  // Används pekarvärdet i fältet e bara läsande? Avrefererat och läst, fält
  // via -> lästa, jämfört, testat, konverterat till `const T*`, eller bundet
  // till/skickat som `const T*`.
  bool readOnlyPointerUse(const Expr* e) {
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
      if (const auto* b = dyn_cast<BinaryOperator>(up)) return b->isComparisonOp();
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
        unsigned first = isa<CXXOperatorCallExpr>(call) && isa<CXXMethodDecl>(f) ? 1 : 0;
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
  bool constDestination(const Expr* e) {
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
      if (const auto* lambda = dyn_cast<LambdaExpr>(up)) return !lambda->isMutable();
      if (const auto* call = dyn_cast<CallExpr>(up)) {
        const FunctionDecl* f = call->getDirectCallee();
        if (f == nullptr) return false;
        if (readingStdCall(*call, *f)) return readingResultOk(*call);  // STN-153
        unsigned first = isa<CXXOperatorCallExpr>(call) && isa<CXXMethodDecl>(f) ? 1 : 0;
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
  bool positionCopy(const CallExpr& call, const FunctionDecl& f, unsigned k) const {
    const auto* mc = dyn_cast<CXXMemberCallExpr>(&call);
    const auto* md = dyn_cast<CXXMethodDecl>(&f);
    if (mc == nullptr || md == nullptr || !md->isInstance() || md->isConst() ||
        !f.getASTContext().getSourceManager().isInSystemHeader(f.getLocation()))
      return false;
    const Expr* object = mc->getImplicitObjectArgument();
    if (object == nullptr || object->getType().getNonReferenceType().isConstQualified()) return false;
    auto [position, range] = types_.positionArgs(f);
    return (position && k == 0) || range;
  }

  // STN-123: en kopia av ett const-objekt av en skrivbar vytyp till något som
  // inte är const ger skrivåtkomst till det vyn pekar på. Egna konstruktorer
  // granskas i sin kropp (parametern är const där).
  Reason viewCopy(const CXXConstructExpr& ce) {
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
  Reason viewArgument(const CallParts& c) {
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

  static bool constTarget(QualType t) {
    return (t->isReferenceType() || t->isPointerType()) && t->getPointeeType().isConstQualified();
  }

  // Används värdet av e (en T& eller T*) bara för att läsa?
  bool readOnlyUse(const Expr* e) const {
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
        if (const auto* md = dyn_cast<CXXMethodDecl>(f); md != nullptr && md->isInstance() && isa<CXXOperatorCallExpr>(call)) {
          if (call->getArg(0) == cur) return md->isConst();
          first = 1;
        }
        for (unsigned i = first; i < call->getNumArgs(); ++i) {
          if (call->getArg(i) != cur) continue;
          if (i - first >= f->getNumParams()) return false;
          QualType p = f->getParamDecl(i - first)->getType();
          return !p->isReferenceType() || p->getPointeeType().isConstQualified();
        }
        return false;
      }
      return false;
    }
  }

  // STN-118: make_unique_for_overwrite/make_shared_for_overwrite
  // standardinitierar (`new T`, [unique.ptr.create]): en skalär eller ett fält
  // utan initierare får ett obestämt värde.
  Reason forOverwrite(const FunctionDecl& callee) {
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
  static bool formatOutput(const FunctionDecl& fd) {
    if (!inSystemHeader(fd)) return false;
    std::string n = trustName(fd);
    return n == "std::format" || n == "std::print" || n == "std::println" || n == "fmt::format" ||
           n == "fmt::print" || n == "fmt::println";
  }

  // std::print, std::println, fmt::print och fmt::println: skriver ut.
  static bool printsOutput(const FunctionDecl& fd) {
    if (!formatOutput(fd)) return false;
    std::string n = trustName(fd);
    return n != "std::format" && n != "fmt::format";
  }

  // Ett formaterat argument som std::formatter för char klarar själv.
  static bool formattable(const Expr* arg) {
    if (literalChoice(arg)) return true;
    QualType t = arg->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType();
    if (t->isBooleanType() || t->isIntegerType()) return !t->isEnumeralType();
    if (t->isRealFloatingType()) return true;
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
    if (spec == nullptr || spec->getTemplateArgs().size() == 0) return false;
    std::string name = spec->getSpecializedTemplate()->getQualifiedNameAsString();
    if (name != "std::basic_string" && name != "std::basic_string_view") return false;
    const TemplateArgument& ch = spec->getTemplateArgs()[0];
    return ch.getKind() == TemplateArgument::Type && ch.getAsType()->isSpecificBuiltinType(BuiltinType::Char_S);
  }

  Reason formatArguments(const CallParts& c) {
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

  // printf, fprintf, puts and putchar of the C library.
  static std::string cOutputName(const FunctionDecl& fd) {
    if (!inSystemHeader(fd) || fd.getIdentifier() == nullptr) return "";
    const DeclContext* dc = fd.getDeclContext()->getRedeclContext();
    if (!dc->isTranslationUnit() && !(dc->isNamespace() && cast<NamespaceDecl>(dc)->getName() == "std")) return "";
    StringRef n = fd.getName();
    if (n == "printf" || n == "fprintf" || n == "puts" || n == "putchar") return n.str();
    return "";
  }

  // STN-170: printf and fprintf(stdout|stderr) with an ordinary string
  // literal as the format, which clang's format analysis reads: every
  // conversion takes one argument whose type matches it exactly (or after
  // the default promotions), no %n (it writes), no %p, no `*` and no
  // positional arguments, and %s only with a C string of known text
  // (cStringSource). puts takes such a C string, putchar a number. Each
  // argument is read; the call writes the output and nothing else, so it
  // must have the right to a side effect.
  Reason cOutput(const CallParts& c, const std::string& name, bool effectHere) {
    if (!effectHere) return "side effect inside expression: call to '" + name + "' writes output";
    auto readArg = [&](const Expr* a) -> Reason {
      markRead(a);
      return expr(a);
    };
    if (name == "putchar") {
      if (c.args.size() != 1) return "'putchar' with " + std::to_string(c.args.size()) + " arguments";
      if (auto r = readArg(c.args[0])) return r;
    } else if (name == "puts") {
      if (c.args.size() != 1 || !cStringSource(c.args[0]))
        return std::string("'puts' of a C string whose text is not known to end (STN-170: a literal or c_str())");
      if (auto r = readArg(c.args[0])) return r;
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
        if (h.specs[k].string) ok = ok && cStringSource(a);
        else ok = ok && !a->getType()->isPointerType() && a->getType()->isScalarType();
        if (!ok)
          return "argument " + std::to_string(i + 1) + " of '" + name + "' has type " + a->getType().getAsString() +
                 ", which its conversion does not take (STN-170: matching scalars, %s with a literal or c_str())";
        if (auto r = readArg(a)) return r;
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
  Reason ostreamIterator(const CallParts& c, const CXXConstructorDecl& ctor) {
    const auto* spec = cast<ClassTemplateSpecializationDecl>(ctor.getParent());
    QualType value = spec->getTemplateArgs()[0].getAsType().getCanonicalType().getUnqualifiedType();
    bool scalar = (value->isIntegerType() && !value->isEnumeralType()) || value->isRealFloatingType() ||
                  value->isBooleanType();
    const auto* vs = dyn_cast_or_null<ClassTemplateSpecializationDecl>(value->getAsCXXRecordDecl());
    bool text = vs != nullptr && vs->getTemplateArgs().size() > 0 &&
                (vs->getSpecializedTemplate()->getQualifiedNameAsString() == "std::basic_string" ||
                 vs->getSpecializedTemplate()->getQualifiedNameAsString() == "std::basic_string_view") &&
                vs->getTemplateArgs()[0].getAsType()->isSpecificBuiltinType(BuiltinType::Char_S);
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

  Reason callWith(const CallParts& c, bool effectHere) {
    if (std::string out = cOutputName(*c.callee); !out.empty()) return cOutput(c, out, effectHere);
    if (const auto* ctor = dyn_cast<CXXConstructorDecl>(c.callee); ctor != nullptr && ostreamIteratorCtor(*ctor) &&
                                                                    !ctor->isCopyOrMoveConstructor())
      return ostreamIterator(c, *ctor);
    if (auto r = forOverwrite(*c.callee)) return r;
    if (auto r = formatArguments(c)) return r;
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
    if (effectHere)
      if (const CallExpr* algorithm = eraseRemove(c)) effectGranted_.insert(algorithm);
    positionReads(c, effectHere);
    const FunctionDecl& callee = *c.callee;
    if (auto r = recordCallee(callee, c.dispatch)) return r;
    if (auto r = moveOrder(c)) return r;
    std::vector<Use> captured;
    if (auto r = lambdaArguments(c, captured)) return r;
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
    if (c.object != nullptr)
      if (auto r = object(c.object, c.arrow)) return r;
    for (unsigned i = 0; i < c.args.size(); ++i)
      if (!literalArg(c, i))
        if (auto r = callArgument(c, i)) return r;
    if (auto r = checkUses(uses, effectHere, "'" + displayName(callee) + "'", c.dispatch ? nullptr : &callee)) return r;
    return portEffect(c, uses, effectHere);
  }

  // Ett anrop som når en port (dispatch, eller ett argument som är eller
  // innehåller en portreferens) kan nå vad som helst utanför funktionen:
  // implementationen kan hålla referenser till samma objekt som parametrarna,
  // *this eller kontexten (satta i en konstruktor), och anropa tillbaka
  // (återinträde). Det är alltid en sidoeffekt, och inget lån in i något
  // annat än en lokal variabel får leva över anropet.
  // Dispatchande anrop: referensargumenten som inte är lokala, för STN-55
  // (implementationerna kan ligga i andra TU:er, Classify avgör).
  void recordDispatch(const CallParts& c, const std::vector<Use>& given) {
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

 public:
  void recordDispatchCalls(std::vector<DispatchCall>* out) { dispatchCalls_ = out; }

 private:
  // a local variable (not a reference) of a polymorphic class that may
  // be a value: its dynamic type is its own, and its fields are values, so it
  // reaches no port, also converted to a base.
  bool ownPolymorphic(const Expr* e) {
    const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
    const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    return vd != nullptr && vd->hasLocalStorage() && !vd->getType()->isReferenceType() &&
           types_.polymorphicValue(vd->getType());
  }

  // a copy or move of a polymorphic object only from a local variable
  // (not a reference) or a temporary of exactly that class; anything else may
  // slice (a derived object, or one behind a reference).
  Reason polymorphicCopy(const CXXConstructExpr& ce) {
    const CXXConstructorDecl* ctor = ce.getConstructor();
    const CXXRecordDecl* cls = ctor->getParent();
    if (!ctor->isCopyOrMoveConstructor() || !cls->isPolymorphic() || ce.getNumArgs() < 1) return std::nullopt;
    return polymorphicSource(*cls, ce.getArg(0));
  }

  // std::unique_ptr<D> converted to std::unique_ptr<B> (also a
  // converting assignment): D must be a polymorphic value, so the
  // owned object has value fields only and a virtual destructor.
  static const CXXRecordDecl* uniquePointee(QualType t) {
    const auto* sp = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
        t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
    if (sp == nullptr || sp->getSpecializedTemplate()->getQualifiedNameAsString() != "std::unique_ptr" ||
        sp->getTemplateArgs().size() < 1 || sp->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
      return nullptr;
    return sp->getTemplateArgs()[0].getAsType()->getAsCXXRecordDecl();
  }
  Reason ownerConversion(QualType to, const Expr* from) {
    const CXXRecordDecl* b = uniquePointee(to);
    const CXXRecordDecl* d = uniquePointee(from->getType());
    if (b == nullptr || d == nullptr || b->getCanonicalDecl() == d->getCanonicalDecl() || !b->isPolymorphic())
      return std::nullopt;
    if (types_.polymorphicValue(types_.context().getCanonicalTagType(d))) return std::nullopt;
    return "converts std::unique_ptr<" + d->getQualifiedNameAsString() + "> to std::unique_ptr<" +
           b->getQualifiedNameAsString() + ">, and " + d->getQualifiedNameAsString() +
           " is not a polymorphic value (value fields only, a virtual destructor, STN-69)";
  }
  Reason polymorphicOwnerConversion(const CXXConstructExpr& ce) {
    if (ce.getNumArgs() < 1) return std::nullopt;
    return ownerConversion(ce.getType(), ce.getArg(0));
  }

  // The same for an assignment to a local polymorphic value (`s = sq;`).
  // Through a reference (`Shape& s`) the assignment writes the Shape part of
  // whatever s is, as before.
  Reason polymorphicAssignment(const CXXOperatorCallExpr& oc) {
    const auto* md = dyn_cast_or_null<CXXMethodDecl>(oc.getDirectCallee());
    if (md == nullptr || oc.getNumArgs() != 2 || !md->getParent()->isPolymorphic() ||
        !(md->isCopyAssignmentOperator() || md->isMoveAssignmentOperator()) || !ownPolymorphic(oc.getArg(0)))
      return std::nullopt;
    return polymorphicSource(*md->getParent(), oc.getArg(1));
  }

  Reason polymorphicSource(const CXXRecordDecl& klass, const Expr* a) {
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
    return "copies an object of the polymorphic class " + cls->getQualifiedNameAsString() +
           " from one whose dynamic type may differ (STN-50: the copy may slice it)";
  }

  Reason portEffect(const CallParts& c, const std::vector<Use>& uses, bool effectHere) {
    if (c.dispatch) recordDispatch(c, uses);
    bool reaches = c.dispatch;
    for (const Use& u : uses)
      reaches = reaches || (u.e != nullptr && !temporary(u) && !ownPolymorphic(u.e) &&
                            types_.reachesPort(u.e->getType(), u.e == c.object));
    if (!reaches) return std::nullopt;
    std::string callee = "'" + displayName(*c.callee) + "'";
    if (!effectHere) return "side effect inside expression: call to " + callee + " reaches a port" + oneCallSuffix();
    return std::nullopt;  // ett lån som porten kan döda: lånemodellen (changeOutside)
  }

  // STN-74: `v.insert(v.end(), x)`. Ett v.begin()/v.end() (ev. + n) som går
  // direkt till en const_iterator-parameter som är en position eller ett
  // intervall läser bara v: den icke-const överlagringen väljs för att v inte
  // är const, men skrivrätten försvinner i konverteringen. Att iteratorn
  // pekar in i objektet kontrollerar lånemodellen.
  void positionReads(const CallParts& c, bool effectHere) {
    // `std::ranges::subrange{v.begin(), v.end()}`, `std::span(v.begin(), n)`:
    // en std-konstruktor av ett lånevärde (vy, iteratorpar) ändrar inget;
    // iteratorerna läser v, och lånemodellen följer lånen.
    if (const auto* ce = dyn_cast_or_null<CXXConstructExpr>(c.call);
        ce != nullptr && inSystemHeader(*c.callee) && !types_.isValueType(ce->getType()) &&
        types_.isLoanValue(ce->getType())) {
      for (const Expr* a : c.args)
        if (const Expr* call = iteratorSource(a)) readCalls_.insert(call);
      return;
    }
    // STN-39: `std::string(buf.data(), r.ptr)`: en std-konstruktor
    // som bygger elementen ur ett intervall (std.txt: interval(i,j)) läser
    // bara intervallet, också när buf inte är const.
    if (const auto* ce = dyn_cast_or_null<CXXConstructExpr>(c.call); ce != nullptr && inSystemHeader(*c.callee)) {
      for (unsigned i = 0; i < c.args.size(); ++i)
        if (types_.libraryIntervalArg(*c.callee, i))
          if (const Expr* call = iteratorSource(c.args[i])) readCalls_.insert(call);
    }
    // STN-78: std::sort(v.begin(), v.end()) som sats: anropet, inte begin(),
    // ändrar v genom iteratorerna (lånemodellen, STN-77). En niebloid
    // (std::ranges::sort) är samma sak som en fri funktion.
    bool freeFunction = c.object == nullptr && c.callee->getOverloadedOperator() == OO_None &&
                        !isa<CXXMethodDecl>(c.callee);
    if (effectHere && inSystemHeader(*c.callee) && (freeFunction || !niebloid(*c.callee).empty())) {
      for (const Expr* a : c.args)
        if (const Expr* call = iteratorSource(a)) readCalls_.insert(call);
      return;
    }
    // `it != v.end()`: en jämförelse av iteratorer läser bara (lånemodellen
    // kräver att de pekar in i samma objekt).
    if (inSystemHeader(*c.callee) && isComparison(c.callee->getOverloadedOperator())) {
      std::vector<const Expr*> all(c.args.begin(), c.args.end());
      if (c.object != nullptr) all.push_back(c.object);
      for (const Expr* a : all)
        if (const Expr* call = iteratorSource(a)) readCalls_.insert(call);
      return;
    }
    if (c.object == nullptr || !inSystemHeader(*c.callee)) return;
    auto [position, range] = types_.positionArgs(*c.callee);
    if (!position && !range) return;
    for (unsigned i = 0; i < c.args.size() && i < c.callee->getNumParams(); ++i) {
      if (!(position && i == 0) && !range) continue;
      if (!isConstIterator(c.callee->getParamDecl(i)->getType())) continue;
      if (const Expr* call = iteratorSource(c.args[i])) readCalls_.insert(call);
    }
  }

  // STN-85: erase-remove-idiomet, `c.erase(ALG(c.begin(), c.end(), ...), c.end())`
  // med ALG = std::remove, std::remove_if eller std::unique, samma kända väg c
  // överallt och erase som får ha sidoeffekt. Algoritmen ändrar bara element i
  // [c.begin(), c.end()), aldrig storleken, så c.end() är samma iterator vilken
  // ordning argumenten än beräknas i. Den inre algoritmen får då samma rätt till
  // sidoeffekt som erase; lånemodellen granskar båda anropen som vanligt.
  const CallExpr* eraseRemove(const CallParts& c) const {
    if (c.object == nullptr || c.arrow || c.args.size() != 2 || !inSystemHeader(*c.callee) ||
        c.callee->getNameAsString() != "erase")
      return nullptr;
    const auto* algorithm = dyn_cast<CallExpr>(throughConversions(c.args[0]));
    if (algorithm == nullptr || isa<CXXMemberCallExpr, CXXOperatorCallExpr>(algorithm) || algorithm->getNumArgs() < 2)
      return nullptr;
    const FunctionDecl* fd = algorithm->getDirectCallee();
    if (fd == nullptr || isa<CXXMethodDecl>(fd) || !inSystemHeader(*fd)) return nullptr;
    std::string name = fd->getQualifiedNameAsString();
    if (name != "std::remove" && name != "std::remove_if" && name != "std::unique") return nullptr;
    std::optional<Path> container = pathOf(c.object);
    if (!container || container->open) return nullptr;
    bool form = containerCall(algorithm->getArg(0), {"begin", "cbegin"}, *container) &&
                containerCall(algorithm->getArg(1), {"end", "cend"}, *container) &&
                containerCall(c.args[1], {"end", "cend"}, *container);
    return form ? algorithm : nullptr;
  }

  // Genom implicita omslag och std-iteratorkonverteringar (iterator -> const_iterator).
  static const Expr* throughConversions(const Expr* e) {
    for (;;) {
      e = e->IgnoreParenImpCasts();
      if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
      else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
      else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
      else if (const auto* ce = dyn_cast<CXXConstructExpr>(e);
               ce != nullptr && ce->getNumArgs() == 1 && inSystemHeader(*ce->getConstructor()))
        e = ce->getArg(0);
      else
        return e;
    }
  }

  // `c.begin()` (ett av namnen) direkt på vägen c, utan aritmetik.
  bool containerCall(const Expr* e, std::initializer_list<const char*> names, const Path& c) const {
    const auto* mc = dyn_cast<CXXMemberCallExpr>(throughConversions(e));
    if (mc == nullptr || mc->getNumArgs() != 0 || !inSystemHeader(*mc->getMethodDecl())) return false;
    std::string name = mc->getMethodDecl()->getNameAsString();
    if (std::none_of(names.begin(), names.end(), [&](const char* n) { return name == n; })) return false;
    const auto* member = dyn_cast<MemberExpr>(mc->getCallee()->IgnoreParens());
    if (member == nullptr || member->isArrow()) return false;
    std::optional<Path> p = pathOf(mc->getImplicitObjectArgument());
    return p && !p->open && p->root == c.root && p->fields == c.fields;
  }

  static bool isComparison(OverloadedOperatorKind k) {
    return k == OO_EqualEqual || k == OO_ExclaimEqual || k == OO_Less || k == OO_Greater || k == OO_LessEqual ||
           k == OO_GreaterEqual;
  }

  // En iterator vars operator* ger en const-referens (const_iterator).
  static bool isConstIterator(QualType t) {
    const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition() || !TypeRules::isGslPointerRecord(*rd)) return false;
    bool any = false;
    for (const CXXMethodDecl* m : rd->getDefinition()->methods()) {
      if (m->getOverloadedOperator() != OO_Star || m->getNumParams() != 0) continue;
      const auto* ref = m->getReturnType()->getAs<LValueReferenceType>();
      if (ref == nullptr || !ref->getPointeeType().isConstQualified()) return false;
      any = true;
    }
    return any;
  }

  // Anropet v.begin()/v.end() bakom en konvertering till const_iterator och
  // ev. `+ n`/`- n`: en std-metod som std.txt säger bara läser och som ger en iterator.
  const Expr* iteratorSource(const Expr* e) const {
    for (;;) {
      e = e->IgnoreParenImpCasts();
      if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
      else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
      else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
      else if (const auto* ce = dyn_cast<CXXConstructExpr>(e); ce != nullptr && ce->getNumArgs() == 1 &&
                                                               inSystemHeader(*ce->getConstructor()))
        e = ce->getArg(0);
      else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e);
               oc != nullptr && (oc->getOperator() == OO_Plus || oc->getOperator() == OO_Minus) &&
               oc->getNumArgs() == 2 && oc->getDirectCallee() != nullptr && inSystemHeader(*oc->getDirectCallee()))
        e = oc->getArg(0);
      else if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && endPointer(*b))
        e = b->getLHS();
      else
        break;
    }
    // Ett fritt std-anrop med behållaren först (std::begin(v), [iterator.range]):
    // samma sak som metoden, om std.txt säger att det bara läser.
    if (const auto* fc = dyn_cast<CallExpr>(e); fc != nullptr && !isa<CXXMemberCallExpr, CXXOperatorCallExpr>(fc)) {
      const FunctionDecl* fd = fc->getDirectCallee();
      if (fd == nullptr || !inSystemHeader(*fd) || isa<CXXMethodDecl>(fd) || fc->getNumArgs() != 1) return nullptr;
      QualType frt = fd->getReturnType();
      const CXXRecordDecl* fres = frt->getAsCXXRecordDecl();
      bool fiter = frt->isPointerType() || (fres != nullptr && TypeRules::isGslPointerRecord(*fres));
      // STN-134: std::back_inserter(c) läser c; skrivningarna genom
      // iteratorn ändrar c, och det följer lånemodellen (holdsWhole).
      fiter = fiter || (fres != nullptr && types_.libraryHoldsWhole(*fd));
      return fiter && types_.libraryReads(*fd) ? fc : nullptr;
    }
    const auto* mc = dyn_cast<CXXMemberCallExpr>(e);
    // getMethodDecl() is null for a call through a member pointer, `(s.*pm)(x)`.
    if (mc == nullptr || mc->getMethodDecl() == nullptr) return nullptr;
    const CXXMethodDecl* md = mc->getMethodDecl();
    QualType rt = md->getReturnType();
    const CXXRecordDecl* result = rt->getAsCXXRecordDecl();
    // std::array::iterator är en pekare.
    bool iterator = rt->isPointerType() || (result != nullptr && TypeRules::isGslPointerRecord(*result));
    if (md->isConst() || !types_.libraryReads(*md) || !iterator) return nullptr;
    return mc;
  }

  // STN-75: initieraren av ett arrayfält i en värdetyps initieringslista
  // (std::array<int, 2>{2, 3}). Elementen och fyllnaden granskas; arrayen blir
  // aldrig ett eget värde. nullopt = inte ett sådant fält (granskas som vanligt).
  std::optional<Reason> arrayFieldInit(const InitListExpr* parent, const Expr* init) {
    if (!init->getType()->isConstantArrayType()) return std::nullopt;
    const RecordDecl* rd = parent->getType()->getAsRecordDecl();
    if (rd == nullptr || !types_.isValueType(parent->getType())) return std::nullopt;
    // Elementen ska själva vara värden: en betrodd typ får inte gömma lån
    // (pekare, iteratorer) i ett arrayfält.
    QualType element = init->getType();
    while (const ArrayType* at = element->getAsArrayTypeUnsafe()) element = at->getElementType();
    if (!types_.isValueType(element))
      return std::string("array field of ") + types_.typeName(parent->getType()) + " with elements of type " +
             types_.typeName(element);
    return arrayElements(init);
  }

  Reason arrayElements(const Expr* init) {
    init = init->IgnoreImplicit();
    if (const auto* d = dyn_cast<CXXDefaultInitExpr>(init)) return arrayElements(d->getExpr());
    if (isa<StringLiteral>(init)) return std::nullopt;
    // `Q q[2];`: varje element standardkonstrueras. En trivial konstruktor
    // lämnar elementen oinitierade.
    if (const auto* ce = dyn_cast<CXXConstructExpr>(init); ce != nullptr && ce->getType()->isConstantArrayType()) {
      if (ce->getConstructor()->isTrivial() && !ce->requiresZeroInitialization())
        return std::string("the elements of an array of ") +
               types_.typeName(ce->getType()->getAsArrayTypeUnsafe()->getElementType()) + " are not initialized";
      return constructorCall(*ce);
    }
    if (isa<ImplicitValueInitExpr>(init)) {
      // {}: elementen värdeinitieras; samma sak som `T{}` för elementtypen.
      QualType element = init->getType()->getAsArrayTypeUnsafe()->getElementType();
      if (const CXXRecordDecl* erd = element->getAsCXXRecordDecl(); erd != nullptr && erd->hasDefinition())
        for (const CXXConstructorDecl* c : erd->ctors())
          if (c->isDefaultConstructor() && !c->isTrivial())
            if (auto r = recordUserCode(*c)) return r;
      return std::nullopt;
    }
    const auto* il = dyn_cast<InitListExpr>(init);
    if (il == nullptr) return std::string("initializer of array type (") + init->getStmtClassName() + ")";
    for (const Expr* element : il->inits()) {
      if (element->getType()->isConstantArrayType()) {
        if (auto r = arrayElements(element)) return r;
      } else if (auto r = expr(element)) {
        return r;
      }
    }
    if (const Expr* filler = il->getArrayFiller(); filler != nullptr && il->hasArrayFiller()) {
      if (filler->getType()->isConstantArrayType()) {  // en rad i m[N][M] = {}
        if (auto r = arrayElements(filler)) return r;
      } else if (auto r = expr(filler)) {
        return r;
      }
    }
    return std::nullopt;
  }

  // Ett värde utan kod vid körning. En tom klass med en icke-trivial
  // destruktor är det inte: binds resultatet till en referens materialiseras
  // en temporär vid körning, och den förstörs vid körning (F4 i den
  // adversariella granskningen). Undantaget får bara stryka det som inte
  // körs (P-b i docs/stone_model.md); destruktorn granskas som vanligt.
  static bool constantValue(QualType t) {
    if (t->isArithmeticType() || t->isEnumeralType()) return true;
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    return rd != nullptr && rd->hasDefinition() && rd->isEmpty() && rd->hasTrivialDestructor();
  }

  // Ett const-objekt av en tom klass (niebloiden std::ranges::sort): utan
  // fält kan det inte överlappa något som skrivs.
  static bool emptyConstObject(const Use& u) {
    if (u.e == nullptr || u.mode != Mode::constRef) return false;
    const CXXRecordDecl* rd = u.e->getType()->getAsCXXRecordDecl();
    return rd != nullptr && rd->hasDefinition() && rd->isEmpty();
  }

  // En temporär, eller std::move(x) (förbrukas; movedFrom har kontrollerat x).
  bool temporary(const Use& u) const { return u.e != nullptr && (isTemporary(u.e) || moveArg(u.e) != nullptr); }
  std::optional<Path> pathOfUse(const Use& u) const {
    if (u.path) return u.path;
    if (u.pointer) return std::nullopt;
    return pathOf(u.e);
  }
  // Texten för ett pekarargument utan väg: pekarens namn eller uttrycket
  // (`c ? &a : &s.game_`).
  std::string pointerText(const Use& u) const {
    if (std::optional<Path> q = pathOf(u.e)) return q->text;
    std::string out;
    llvm::raw_string_ostream os(out);
    LangOptions lo;
    lo.CPlusPlus = true;
    u.e->IgnoreImpCasts()->printPretty(os, nullptr, PrintingPolicy(lo));
    return out;
  }
  static QualType useType(const Use& u) {
    QualType t = u.e->getType();
    return u.pointer ? t->getPointeeType() : t;
  }

  // STN-53, STN-55, STN-166: ett pekarargument kan peka på samma
  // objekt som en kontextreferens, precis som referensargumentet `*p`. För
  // aliasreglerna blir det en referensanvändning: const om det utpekade är
  // const, med vägen till x för `&x` (texten `&x`), annars okänd väg.
  std::vector<Use> withPointerArguments(const std::vector<Use>& uses) const {
    std::vector<Use> out = uses;
    for (Use& u : out) {
      if (u.mode != Mode::value || u.e == nullptr || u.path || temporary(u)) continue;
      QualType t = u.e->getType();
      if (!t->isPointerType() || t->getPointeeType()->isFunctionType()) continue;
      // Ett standardargument (`reset(pointer p = pointer())`) kommer inte från
      // anroparen; en nollpekare och `this` är inget annat objekt.
      if (isa<CXXDefaultArgExpr>(stripNoOp(u.e))) continue;
      const Expr* bare = u.e->IgnoreParenImpCasts();
      if (isa<CXXThisExpr, CXXNullPtrLiteralExpr, GNUNullExpr, CXXScalarValueInitExpr>(bare)) continue;
      if (const auto* lit = dyn_cast<IntegerLiteral>(bare); lit != nullptr && lit->getValue() == 0) continue;
      u.pointer = true;
      u.mode = t->getPointeeType().isConstQualified() ? Mode::constRef : Mode::mutRef;
      if (const auto* a = dyn_cast<UnaryOperator>(bare); a != nullptr && a->getOpcode() == UO_AddrOf)
        if (std::optional<Path> p = pathOf(a->getSubExpr())) {
          p->text = "&" + p->text;
          u.path = std::move(p);
        }
    }
    return out;
  }

  // The use is the object a loan-value pointer points to: `p` as the object of
  // `p->m()`, `*p`, or a field of either (`p->f`, `(*p).f`).
  bool throughLoanPointer(const Use& u) {
    if (u.e == nullptr) return false;
    if (u.pointer) return types_.isLoanValue(u.e->getType());
    const Expr* e = stripNoOp(u.e);
    // The object of `p->m()` is the pointer itself (the call's arrow).
    if (e->getType()->isPointerType()) return types_.isLoanValue(e->getType());
    for (;;) {
      if (const auto* m = dyn_cast<MemberExpr>(e); m != nullptr && isa<FieldDecl>(m->getMemberDecl())) {
        if (m->isArrow()) return types_.isLoanValue(m->getBase()->getType());
        e = stripNoOp(m->getBase());
        continue;
      }
      if (const auto* d = dyn_cast<UnaryOperator>(e); d != nullptr && d->getOpcode() == UO_Deref)
        return types_.isLoanValue(d->getSubExpr()->getType());
      return false;
    }
  }

  // Sidoeffekt- och aliasingreglerna för ett anrops referensargument.
  Reason checkUses(const std::vector<Use>& uses, bool effectHere, const std::string& callee,
                   const FunctionDecl* direct = nullptr) {
    for (const Use& u : uses) {
      if (u.mode == Mode::value || temporary(u)) continue;
      // Ett T&-argument till egen kod; den anropades paramInit avgör (kärnan).
      if (u.e != nullptr && outArgs_.contains(u.e->IgnoreParens())) continue;
      if (std::optional<Path> p = pathOfUse(u))
        if (u.e != nullptr || !aliasUses_.contains(dyn_cast_or_null<VarDecl>(p->root)))
          if (auto r = boundUnassigned(*p)) return r;
    }
    bool modifies = false;
    for (const Use& u : uses) modifies = modifies || (u.mode == Mode::mutRef && !temporary(u));
    if (modifies && !effectHere)
      return "side effect inside expression: call to " + callee + " modifies its arguments" + oneCallSuffix();
    if (auto r = hiddenAlias(uses, effectHere, callee, direct)) return r;

    for (std::size_t i = 0; i < uses.size(); ++i) {
      if (uses[i].mode != Mode::mutRef || temporary(uses[i])) continue;
      // STN-190: a function bound to F&& (`std::async(sum, v)`) is no place.
      if (uses[i].e != nullptr && uses[i].e->getType()->isFunctionType()) continue;
      // a standard stream for a stream parameter is no place in the
      // program's data (its assumption is recorded at the argument).
      if (uses[i].e != nullptr &&
          (!standardStream(uses[i].e).empty() || inputStream(uses[i].e) == "std::cin"))
        continue;
      // STN-26: målet för en skrivning ska vara känt (G4). Överlapp mellan
      // argumenten (G3) avgör lånemodellen.
      std::optional<Path> p = pathOfUse(uses[i]);
      // STN-112: the object behind an observing pointer (`p->m()`,
      // `(*p).m()`), written as through an assignment `p->f = v`: the loan
      // model follows what p borrows.
      if (!p && throughLoanPointer(uses[i])) {
        noteUnknownWrite();
        continue;
      }
      if (!p) return std::string("argument for a non-const reference must be a variable or a field");
      noteWrite(*p);
    }
    return std::nullopt;
  }

  // Kontextreferenser (`Context& game_`) är dolda referensargument: ett
  // referensargument som kan nå samma typ som en annan arguments dolda
  // referens kan vara samma objekt (utom när båda bara läser). Och en icke-const
  // dold referens kan skrivas genom, även av en const-metod: en sidoeffekt.
  Reason hiddenAlias(const std::vector<Use>& given, bool effectHere, const std::string& callee,
                     const FunctionDecl* direct) {
    const std::vector<Use> uses = withPointerArguments(given);
    auto text = [&](const Use& u) {
      if (std::optional<Path> p = pathOfUse(u)) return p->text;
      if (u.pointer && u.e != nullptr) return pointerText(u);
      return std::string("argument");
    };
    for (std::size_t i = 0; i < uses.size(); ++i) {
      if (uses[i].mode == Mode::value || uses[i].e == nullptr || temporary(uses[i])) continue;
      for (const TypeRules::HiddenRef& h : types_.hiddenRefs(useType(uses[i]))) {
        std::string ref = "reference field '" + recordName(*cast<CXXRecordDecl>(h.field->getParent())) + "::" +
                          h.field->getNameAsString() + "' of '" + text(uses[i]) + "'";
        if (!h.isConst && !effectHere) {
          std::string why = "side effect inside expression: call to " + callee + " may modify through " + ref;
          // STN-109: ett direkt anrop är ingen sidoeffekt om den anropade
          // (transitivt) inte skriver genom dolda referenser; Classify avgör.
          if (direct == nullptr || effects_ == nullptr) return why;
          effects_->readOnlyCalls.emplace(usrOf(*direct), why);
        }
        for (std::size_t j = 0; j < uses.size(); ++j) {
          if (j == i || uses[j].mode == Mode::value || uses[j].e == nullptr || temporary(uses[j])) continue;
          QualType other = uses[j].e->getType();
          if (other->isPointerType()) other = other->getPointeeType();
          bool hit = types_.reaches(other, h.type);
          bool otherConst = uses[j].mode == Mode::constRef;
          for (const TypeRules::HiddenRef& g : types_.hiddenRefs(other))
            if (types_.reaches(g.type, h.type) || types_.reaches(h.type, g.type)) {
              hit = true;
              otherConst = otherConst && g.isConst;
            }
          if (hit && !(h.isConst && otherConst)) {
            // s.m(s.own): själva vägarna överlappar, det är det verkliga aliaset.
            std::optional<Path> pi = pathOfUse(uses[i]);
            std::optional<Path> pj = pathOfUse(uses[j]);
            auto direct = [](const std::optional<Path>& p) {
              return p && std::ranges::none_of(p->fields, [](const FieldDecl* f) { return f->getType()->isReferenceType(); });
            };
            if (direct(pi) && direct(pj) && pi->overlaps(*pj) &&
                (uses[i].mode == Mode::mutRef || uses[j].mode == Mode::mutRef))
              return "operands '" + pi->text + "' and '" + pj->text + "' of the call to " + callee +
                     " may be the same object and one is changed";
            return "argument '" + text(uses[j]) + "' may refer to the same object as " + ref;
          }
        }
      }
    }
    // Ett argument genom en kontextreferens (`m.game_.x`) ligger i ett okänt
    // T-objekt: det kan vara (en del av) varje annat argument som når T.
    // Två vägar genom samma referensfält jämförs som vanliga vägar.
    for (std::size_t i = 0; i < uses.size(); ++i) {
      if (uses[i].mode == Mode::value || uses[i].e == nullptr || temporary(uses[i])) continue;
      std::optional<Path> p = pathOfUse(uses[i]);
      if (!p) continue;
      for (std::size_t k = 0; k < p->fields.size(); ++k) {
        const FieldDecl* f = p->fields[k];
        if (!f->getType()->isReferenceType()) continue;
        QualType target = f->getType()->getPointeeType();
        bool refConst = target.isConstQualified();
        for (std::size_t j = 0; j < uses.size(); ++j) {
          if (j == i || uses[j].mode == Mode::value || uses[j].e == nullptr || temporary(uses[j])) continue;
          std::optional<Path> q = pathOfUse(uses[j]);
          if (q && q->root == p->root && q->fields.size() > k &&
              std::equal(p->fields.begin(), p->fields.begin() + k + 1, q->fields.begin()))
            continue;  // samma referens: vägarna avgör
          QualType other = uses[j].e->getType();
          if (other->isPointerType()) other = other->getPointeeType();
          // Ligger argumentet j i T-objektet? En väg från *this, en lokal
          // variabel eller en värdeparameter genom värdefält ligger bara i
          // objekt av typerna längs vägen; från en referensparameter även i
          // det parametern ligger i.
          bool inside = types_.reaches(target, other);
          if (q && !q->open) {
            bool known = true;
            inside = false;
            for (const FieldDecl* g : q->fields) {
              if (g->getType()->isReferenceType()) known = false;
              else if (types_.reaches(target, g->getType()) && TypeRules::typeKey(g->getType()) == TypeRules::typeKey(target))
                inside = true;
            }
            if (const auto* root = dyn_cast_or_null<ParmVarDecl>(q->root); root && root->getType()->isReferenceType())
              inside = inside || types_.reaches(target, root->getType());
            if (!known) inside = types_.reaches(target, other);
          }
          bool hit = types_.reaches(other, target) || inside;
          bool otherConst = uses[j].mode == Mode::constRef;
          for (const TypeRules::HiddenRef& g : types_.hiddenRefs(other))
            if (types_.reaches(g.type, target) || types_.reaches(target, g.type)) {
              hit = true;
              otherConst = otherConst && g.isConst;
            }
          bool mineConst = uses[i].mode == Mode::constRef || refConst;
          if (hit && !(mineConst && otherConst))
            return "arguments '" + p->text + "' (through reference field '" +
                   recordName(*cast<CXXRecordDecl>(f->getParent())) + "::" + f->getNameAsString() +
                   "') and '" + (q ? q->text : std::string("argument")) + "' may refer to the same object";
        }
      }
    }
    return std::nullopt;
  }

  // PORK_POST(R r, c): r har funktionens returtyp (ingen parameter för void),
  // c är ett rent uttryck över r, parametrarna och *this.
  Reason postReason(const FunctionDecl& fd, const LambdaExpr& le) {
    const CXXMethodDecl* op = le.getCallOperator();
    if (op->getDescribedFunctionTemplate() != nullptr) return std::string("PORK_POST result must have a type, not auto");
    QualType ret = fd.getReturnType();
    std::string want = ret->isVoidType() ? "void" : types_.typeName(ret);
    if (ret->isVoidType() ? op->getNumParams() != 0
                          : op->getNumParams() != 1 ||
                                !fd.getASTContext().hasSameUnqualifiedType(
                                    op->getParamDecl(0)->getType().getNonReferenceType(), ret))
      return "PORK_POST result must have the return type " + want;
    for (const LambdaCapture& c : le.captures())
      if (!c.capturesThis() && !(c.capturesVariable() && isa<ParmVarDecl>(c.getCapturedVar())))
        return std::string("PORK_POST can only refer to the result, the parameters and *this");
    const Expr* cond = postConditionExpr(le);
    if (cond == nullptr) return std::string("unsupported PORK_POST");
    // SLV-51: PORK_OLD i eftervillkoret; inte i en konstruktor (inget objekt
    // vid ingången) eller en destruktor.
    postFunction_ = &fd;
    postResult_ = op->getNumParams() == 1 ? op->getParamDecl(0) : nullptr;
    Reason r = expr(cond);
    postFunction_ = nullptr;
    postResult_ = nullptr;
    return r;
  }

  // PORK_OLD(e): ett heltal, bool eller enum, ett rent uttryck över
  // parametrarna och *this, bara i PORK_POST och inte nästlat.
  Reason oldReason(const Expr* value) {
    if (postFunction_ == nullptr) return std::string("PORK_OLD outside PORK_POST");
    if (isa<CXXConstructorDecl>(postFunction_) || isa<CXXDestructorDecl>(postFunction_))
      return std::string("PORK_OLD in a constructor or destructor");
    if (inOld_) return std::string("PORK_OLD inside PORK_OLD");
    if (!value->getType()->isIntegralOrEnumerationType())
      return std::string("PORK_OLD needs an integer, bool or enum value");
    if (postResult_ != nullptr && mentions(value, postResult_))
      return std::string("PORK_OLD of the result");
    inOld_ = true;
    markRead(value);  // STN-144: binds till const T& i pork::old, en läsning (v[0] är en accessor)
    Reason r = expr(value);
    inOld_ = false;
    return r;
  }

  static bool mentions(const Stmt* s, const ValueDecl* d) {
    if (s == nullptr) return false;
    if (const auto* dr = dyn_cast<DeclRefExpr>(s); dr != nullptr && dr->getDecl() == d) return true;
    for (const Stmt* c : s->children())
      if (mentions(c, d)) return true;
    return false;
  }

  // --- Iteratorlån ----------------------------------------------------------

  // STN-39: `it + n`, `it += n` på en std-behållares iterator som är en
  // pekare (std::array): som för en iteratorklass. Annars pekararitmetik.
  bool iteratorStep(const Expr* pointer, const Expr* offset) const {
    return isStdIteratorPointer(pointer->getType()) &&
           offset->getType()->isIntegerType();
  }

  static bool inSystemHeader(const FunctionDecl& fd) {
    return fd.getASTContext().getSourceManager().isInSystemHeader(fd.getLocation());
  }

  // --- Lambdor ---------------------------------------------------------------

  // Fångster: lokala variabler av värdetyp, med referens eller som kopia.
  // Inte this, init-fångster, lokala referenser/lån eller andra lambdor.
  Reason captures(const LambdaExpr& le) {
    if (le.isMutable()) return std::string("mutable lambda (state between calls)");
    for (const LambdaCapture& c : le.captures()) {
      if (c.capturesThis()) return std::string("lambda captures 'this'");
      if (!c.capturesVariable()) return std::string("unsupported lambda capture");
      const auto* vd = dyn_cast<VarDecl>(c.getCapturedVar());
      if (vd == nullptr || vd->isInitCapture()) return std::string("lambda init capture");
      std::string name = vd->getNameAsString();
      if (unassigned_.contains(vd) && !aliasCaptures_.contains({&le, vd}))
        return "local variable '" + name + "' without initializer is captured by a lambda";
      // STN-146: en kopia av en lokal referens läser målet när lambdan skapas
      // (lånemodellen ser läsningen i capture_inits); lambdan håller ett värde.
      if ((refs_.contains(vd) && c.getCaptureKind() != LCK_ByCopy) || lambdas_.contains(vd))
        return "lambda captures local reference '" + name + "'";
      // STN-153: lambdakroppen granskas för sig och vet inte att vyn bara får läsas.
      if (readViews_.contains(vd) && c.getCaptureKind() != LCK_ByCopy)
        return "lambda captures '" + name + "', a view read through a const object, by reference";
      QualType t = vd->getType().getNonReferenceType();
      if (auto w = types_.whyNotValue(t))
        return "lambda captures '" + name + "' of type " + types_.typeName(vd->getType()) + *w;
    }
    // STN-72: fångster som kopia kopieras in i closure-objektet.
    for (const Expr* init : le.capture_inits())
      if (auto r = copiedBy(init)) return r;
    return std::nullopt;
  }

  // En kopia som inte syns som ett uttryck i koden (loopvariabel, fångst):
  // konstruktorns användarkod registreras (STN-72, STN-67).
  Reason copiedBy(const Expr* init) {
    const auto* ce = init ? dyn_cast<CXXConstructExpr>(init->IgnoreImplicit()) : nullptr;
    if (ce == nullptr || ce->getConstructor()->isTrivial()) return std::nullopt;
    // Standardargumenten utvärderas här, i den dolda konstruktionen
    // (`for (Reading item : samples)`, `[sample]` med `Sample(const Sample&,
    // unsigned bias = offset)`, STN-30).
    for (const Expr* a : ce->arguments())
      if (const auto* d = dyn_cast<CXXDefaultArgExpr>(a))
        if (auto r = expr(d->getExpr())) return r;
    return recordUserCode(*ce->getConstructor());
  }

  Reason lambdaVariable(const VarDecl& vd) {
    const Expr* init = vd.getInit() ? vd.getInit()->IgnoreImplicit() : nullptr;
    const auto* le = dyn_cast_or_null<LambdaExpr>(init);
    if (le == nullptr) {
      if (const auto* ce = dyn_cast_or_null<CXXConstructExpr>(init); ce != nullptr && ce->getNumArgs() == 1)
        if (const VarDecl* f = lambdaVar(ce->getArg(0)))
          return "lambda '" + f->getNameAsString() + "' can only be called";
      return "local variable '" + vd.getNameAsString() + "' of lambda type must be initialized with a lambda";
    }
    if (auto r = captures(*le)) return r;
    lambdas_[&vd] = le;
    return std::nullopt;
  }

  // Objektet i `[...] { ... }(args)`: lambdauttrycket som temporär.
  static const LambdaExpr* immediateLambda(const Expr* e) {
    e = e->IgnoreImplicit();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr()->IgnoreImplicit();
    return dyn_cast<LambdaExpr>(e->IgnoreParens());
  }

  const VarDecl* lambdaVar(const Expr* e) const {
    const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
    const auto* vd = dr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    return vd != nullptr && lambdas_.contains(vd) ? vd : nullptr;
  }

  struct LambdaBody {
    Reason reason;
    std::set<const VarDecl*> written;  // fångade variabler som kroppen skriver till
    std::map<std::string, Callee> callees;  // STN-190: what the body calls (also in the function's)
  };

  // Kroppen granskas en gång per instans av operator(), som en egen funktion.
  const LambdaBody& lambdaBody(const CXXMethodDecl& op) {
    const LambdaBody& b = checkLambdaBody(op);
    callees_.insert(b.callees.begin(), b.callees.end());
    return b;
  }
  const LambdaBody& checkLambdaBody(const CXXMethodDecl& op) {
    if (auto it = lambdaBodies_->find(&op); it != lambdaBodies_->end()) return it->second;
    // a lambda that reaches its own operator() again (a generic lambda
    // applied to itself, `self(self, k)`) is recursion through a parameter:
    // rejected, not followed.
    if (activeLambdas_->count(&op) != 0) {
      static const LambdaBody recursive{Reason{"lambda calls itself through a parameter"}, {}, {}};
      return recursive;
    }
    struct Active {
      std::set<const CXXMethodDecl*>& set;
      const CXXMethodDecl* op;
      ~Active() { set.erase(op); }
    } active{*activeLambdas_, &op};
    activeLambdas_->insert(&op);
    LambdaBody out;
    QualType ret = op.getReturnType();
    // STN-40: `[](const auto& x) -> const auto& { return x; }`: en
    // const-referens till en värdetyp, som en funktions (refReturnSource).
    bool refReturn = ret->isLValueReferenceType() && ret->getPointeeType().isConstQualified() &&
                     !types_.whyNotValue(ret->getPointeeType().getUnqualifiedType());
    if (!ret->isVoidType() && !refReturn)
      if (auto w = types_.whyNotValue(ret)) out.reason = "lambda returns " + types_.typeName(ret) + *w;
    for (const ParmVarDecl* p : op.parameters())
      if (!out.reason) out.reason = types_.paramReason(*p);
    if (!out.reason) {
      Checker inner(types_, out.callees, out.written);
      inner.recordEffects(effects_);
      inner.activeLambdas_ = activeLambdas_;
      inner.lambdaBodies_ = lambdaBodies_;  // lambdas returning lambdas, checked once
      if (refReturn) inner.allowRefReturn();
      out.reason = inner.body(op.getBody());
    }
    return lambdaBodies_->emplace(&op, std::move(out)).first->second;
  }

  // STN-79: en lambda direkt som argument till en std-funktion. Den kopieras
  // dit och anropas där: inga referensfångster, och varje instans av
  // operator() granskas som lambdakropp.
  // std::for_each(b, e, f) returnerar f: ett resultat av closure-typ från en
  // std-funktion som fick lambdan som argument (som granskas i callWith).
  // Värdet kastas eller avvisas där det binds (lambdaVariable).
  static bool returnsLambdaArgument(const Expr* e) {
    const auto* call = dyn_cast<CallExpr>(e->IgnoreImplicit());
    const CXXRecordDecl* rd = e->getType()->getAsCXXRecordDecl();
    // std::ranges::for_each returns {last, f} (in_fun_result): the
    // lambda argument and a position in the range. Its value is discarded
    // or rejected where it is bound (the result is no value type).
    if (const auto* sp = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rd);
        sp != nullptr && sp->getSpecializedTemplate()->getQualifiedNameAsString() == "std::ranges::in_fun_result" &&
        sp->getTemplateArgs().size() == 2 && sp->getTemplateArgs()[1].getKind() == TemplateArgument::Type)
      rd = sp->getTemplateArgs()[1].getAsType()->getAsCXXRecordDecl();
    if (call == nullptr || rd == nullptr || !rd->isLambda() || call->getDirectCallee() == nullptr ||
        !inSystemHeader(*call->getDirectCallee()))
      return false;
    for (const Expr* a : call->arguments())
      if (a->getType()->getAsCXXRecordDecl() == rd) return true;  // lambdan själv eller en kopia av en lokal
    return false;
  }

  static const LambdaExpr* lambdaArgument(const Expr* e) {
    for (;;) {
      e = e->IgnoreParenImpCasts();
      if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
      else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
      else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
      else if (const auto* ce = dyn_cast<CXXConstructExpr>(e); ce != nullptr && ce->getNumArgs() == 1 &&
                                                               ce->getType()->getAsCXXRecordDecl() != nullptr &&
                                                               ce->getType()->getAsCXXRecordDecl()->isLambda())
        e = ce->getArg(0);
      else
        break;
    }
    return dyn_cast<LambdaExpr>(e);
  }

  // STN-79: bara en std-funktion som summaries/std.txt markerar
  // (`calls`) anropar lambdan innan den returnerar, i anroparens tråd och ett
  // anrop i taget. Aldrig en överlagring med körpolicy (std::execution::par
  // kör lambdan i flera trådar samtidigt), och aldrig utan sammanfattningar.
  static bool executionPolicy(QualType t) {
    const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
    if (rd == nullptr) return false;
    std::string q = rd->getQualifiedNameAsString();
    return q.find("execution::") != std::string::npos && rd->getName().ends_with("_policy");
  }

  Reason callsNow(const FunctionDecl& callee) const {
    std::string name = trustName(callee);
    // STN-169 före STN-79: utan trust-post är skälet att trådar inte stöds.
    // STN-190: the lambda of a std::async call; recordCallee checks the form.
    if (name == "std::async" && currentCall(callee) != nullptr) return std::nullopt;
    if (threadName(name) && !types_.trustsFunction(name)) return std::string(threadsNotSupported);
    bool policy = callee.getNumParams() > 0 && executionPolicy(callee.getParamDecl(0)->getType());
    if (!policy && types_.callsNow(name)) return std::nullopt;
    return "lambda argument of '" + name + "', which may call it after it returns or in another thread (STN-79)";
  }

  // the argument a binds a parameter of callee whose type is the
  // closure type itself (F, const F&, F&& deduced from the lambda).
  bool closureParameter(const FunctionDecl& callee, const Expr* a) const {
    const CXXRecordDecl* rd = a->getType().getNonReferenceType()->getAsCXXRecordDecl();
    for (const ParmVarDecl* p : callee.parameters())
      if (p->getType().getNonReferenceType()->getAsCXXRecordDecl() == rd) return rd != nullptr;
    return false;
  }

  // the functions that compare for a comparator argument from the
  // program: a function (name or &name), every call operator of a lambda, or
  // the operator() of a class of the program. Standard function objects
  // (std::less<>, std::greater<int>) give none.
  static std::vector<std::pair<const FunctionDecl*, std::string>> programComparators(const Expr* arg) {
    std::vector<std::pair<const FunctionDecl*, std::string>> out;
    const Expr* e = arg->IgnoreParenImpCasts();
    if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_AddrOf)
      e = u->getSubExpr()->IgnoreParenImpCasts();
    if (const auto* dr = dyn_cast<DeclRefExpr>(e))
      if (const auto* fd = dyn_cast<FunctionDecl>(dr->getDecl())) {
        if (!inSystemHeader(*fd)) out.emplace_back(fd, "'" + fd->getNameAsString() + "'");
        return out;
      }
    return comparatorsOfType(arg->getType());
  }

  // the ordering operators of the class an ordering call compares, when
  // no argument is a comparator of the program: every argument (after a
  // niebloid's object) is a default argument, a value or iterator, or one of
  // std::less, std::greater (operator>), std::ranges::less and greater,
  // std::identity. Nothing when another callable takes part.
  std::optional<std::vector<const FunctionDecl*>> elementOrdering(const CallExpr& call,
                                                                  const FunctionDecl& callee) const {
    unsigned first = isa<CXXOperatorCallExpr>(call) && isa<CXXMethodDecl>(callee) ? 1 : 0;
    bool greater = false;
    std::vector<const CXXRecordDecl*> elements;
    bool seen = false;
    for (unsigned i = first; i < call.getNumArgs(); ++i) {
      const Expr* arg = call.getArg(i);
      if (isa<CXXDefaultArgExpr>(arg->IgnoreImplicit())) continue;
      if (callable(arg)) {
        const CXXRecordDecl* rd = arg->getType().getNonReferenceType()->getAsCXXRecordDecl();
        if (rd == nullptr || !rd->getASTContext().getSourceManager().isInSystemHeader(rd->getLocation())) return std::nullopt;
        std::string n = rd->getQualifiedNameAsString();
        if (n == "std::greater" || n == "std::ranges::greater") greater = true;
        else if (n != "std::less" && n != "std::ranges::less" && n != "std::identity") return std::nullopt;
        continue;
      }
      if (!seen) orderedClasses(arg->getType(), elements), seen = true;
    }
    std::vector<const FunctionDecl*> ops;
    for (const CXXRecordDecl* e : elements)
      for (const FunctionDecl* op : userOrdering(e, greater))
        if (std::find(ops.begin(), ops.end(), op) == ops.end()) ops.push_back(op);
    if (ops.empty()) return std::nullopt;
    return ops;
  }

  // the comparator argument, if one of its comparing functions takes an
  // element as a non-const reference: a function, a lambda or a class of the
  // program (as programComparators finds them), or a function pointer.
  static std::optional<std::string> writingComparator(const Expr* arg) {
    for (const auto& [op, shown] : programComparators(arg))
      if (auto bad = writingParameter(*op)) return shown + " (" + *bad + ")";
    QualType t = arg->getType().getNonReferenceType();
    if (t->isFunctionPointerType() || t->isFunctionReferenceType() || t->isFunctionType()) {
      QualType ft = t->isFunctionType() ? t : t->getPointeeType();
      if (const auto* fp = ft->getAs<FunctionProtoType>())
        for (unsigned i = 0; i < fp->getNumParams(); ++i)
          if (QualType p = fp->getParamType(i); p->isLValueReferenceType() && !p.getNonReferenceType().isConstQualified())
            return "a function pointer (parameter " + std::to_string(i + 1) + " is a non-const reference)";
    }
    return std::nullopt;
  }

  static std::vector<std::pair<const FunctionDecl*, std::string>> comparatorsOfType(QualType t) {
    std::vector<std::pair<const FunctionDecl*, std::string>> out;
    const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition() ||
        rd->getASTContext().getSourceManager().isInSystemHeader(rd->getLocation()))
      return out;
    if (rd->isLambda()) {
      std::string at = "'lambda at line " +
                       std::to_string(rd->getASTContext().getSourceManager().getPresumedLineNumber(rd->getLocation())) +
                       "'";
      if (const FunctionTemplateDecl* t = rd->getDependentLambdaCallOperator()) {
        for (const FunctionDecl* sp : t->specializations()) out.emplace_back(sp, at);
      } else if (const CXXMethodDecl* op = rd->getLambdaCallOperator()) {
        out.emplace_back(op, at);
      }
      return out;
    }
    // inherited, `using` and template call operators too.
    std::vector<const FunctionDecl*> ops;
    callOperators(rd, ops);
    for (const FunctionDecl* m : ops)
      out.emplace_back(m, "'" + cast<CXXRecordDecl>(m->getDeclContext())->getQualifiedNameAsString() + "::operator()'");
    return out;
  }

  Reason closureValueArgument(const CallParts& c, const Expr* a) {
    const CXXRecordDecl* cls = a->getType().getNonReferenceType()->getAsCXXRecordDecl();
    if (cls == nullptr || !cls->isLambda() || !inSystemHeader(*c.callee)) return std::nullopt;
    if (!types_.valueClosure(*cls)) return std::string("lambda argument that captures by reference, not a lambda expression");
    if (auto r = callsNow(*c.callee)) return r;
    std::vector<const CXXMethodDecl*> ops;
    if (const FunctionTemplateDecl* t = cls->getDependentLambdaCallOperator()) {
      for (const FunctionDecl* s : t->specializations())
        if (const auto* m = dyn_cast<CXXMethodDecl>(s)) ops.push_back(m);
    } else if (const CXXMethodDecl* m = cls->getLambdaCallOperator()) {
      ops.push_back(m);
    }
    if (ops.empty()) return std::string("lambda argument without an instantiated call operator");
    for (const CXXMethodDecl* op : ops) {
      const LambdaBody& body = lambdaBody(*op);
      if (body.reason) return "in lambda argument: " + *body.reason;
    }
    return std::nullopt;
  }

  Reason lambdaArguments(const CallParts& c, std::vector<Use>& captured) {
    for (const Expr* a : c.args) {
      const LambdaExpr* le = lambdaArgument(a);
      bool variable = false;
      if (le == nullptr) {
        // En lokal lambda (lambdaVariable har granskat fångsterna), kopierad hit.
        const auto* ce = dyn_cast<CXXConstructExpr>(a->IgnoreImplicit());
        if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(a->IgnoreImplicit()))
          ce = dyn_cast<CXXConstructExpr>(m->getSubExpr()->IgnoreImplicit());
        const VarDecl* f = ce != nullptr && ce->getNumArgs() == 1 ? lambdaVar(ce->getArg(0)) : nullptr;
        if (f == nullptr) {
          // another value of closure type (`C{}`, a call that returns a
          // lambda, a parameter): to a std function, which may call it, its
          // body is checked like a lambda argument's. The value itself is
          // checked as an expression.
          if (auto r = closureValueArgument(c, a)) return r;
          continue;
        }
        le = lambdas_.at(f);
        variable = true;
      }
      // a value closure is an ordinary value argument; its body is
      // checked where the callee calls it.
      if (!inSystemHeader(*c.callee) && !variable && types_.valueClosure(*le->getLambdaClass())) continue;
      // a closure that borrows, to a parameter of its own type in a
      // user function: it cannot escape there (borrowingClosure), so the call
      // runs it now, as for a std algorithm.
      if (!inSystemHeader(*c.callee)) {
        if (variable || !types_.borrowingClosure(*le->getLambdaClass()) || !closureParameter(*c.callee, a))
          return std::string("lambda as an argument of a user function");
      } else if (auto r = callsNow(*c.callee)) {
        return r;
      }
      if (!variable)
        if (auto r = captures(*le)) return r;
      std::vector<const CXXMethodDecl*> ops;
      const CXXRecordDecl* cls = le->getLambdaClass();
      if (const FunctionTemplateDecl* t = cls->getDependentLambdaCallOperator()) {
        for (const FunctionDecl* s : t->specializations())
          if (const auto* m = dyn_cast<CXXMethodDecl>(s)) ops.push_back(m);
      } else if (const CXXMethodDecl* m = cls->getLambdaCallOperator()) {
        ops.push_back(m);
      }
      if (ops.empty()) return std::string("lambda argument without an instantiated call operator");
      std::set<const VarDecl*> written;
      for (const CXXMethodDecl* op : ops) {
        const LambdaBody& body = lambdaBody(*op);
        if (body.reason) return "in lambda argument: " + *body.reason;
        written.insert(body.written.begin(), body.written.end());
      }
      // Referensfångster räknas som argument till anropet, som i lambdaCall:
      // const& om kroppen bara läser dem. STN-154: en skriven fångst är ett
      // T&-argument, om den är en lokal eller värdeparameter (inte en
      // referens eller static) som inget annat argument nämner.
      for (const LambdaCapture& cap : le->captures()) {
        if (cap.getCaptureKind() != LCK_ByRef) continue;
        const auto* vd = llvm::cast<VarDecl>(cap.getCapturedVar());
        bool write = written.contains(vd);
        if (write) {
          bool own = vd->hasLocalStorage() && !vd->getType()->isReferenceType() && !refs_.contains(vd);
          for (const Expr* other : c.args)
            if (other != a && mentions(other, vd)) own = false;
          if (c.object != nullptr && mentions(c.object, vd)) own = false;
          if (!own) return "lambda argument writes '" + vd->getNameAsString() + "', captured by reference";
        }
        captured.push_back({nullptr, write ? Mode::mutRef : Mode::constRef, Path{vd, {}, vd->getNameAsString()}});
      }
      lambdaArgs_.insert(a);
    }
    return std::nullopt;
  }

  // Ett lambdaanrop: argumenten som vanligt, fångster med referens som extra
  // argument (T& om kroppen skriver till dem, annars const T&).
  Reason lambdaCall(const CXXMethodDecl& op, const LambdaExpr& le, const std::vector<const Expr*>& args,
                    bool effectHere, const std::string& what) {
    const LambdaBody& body = lambdaBody(op);
    if (body.reason) return "in " + what + ": " + *body.reason;
    std::vector<Use> uses;
    for (unsigned i = 0; i < args.size(); ++i) uses.push_back({args[i], paramMode(op, i)});
    for (const Use& u : uses) {
      if (u.mode == Mode::mutRef) markWrite(u.e);
      else markRead(u.e);
    }
    if (auto r = this->args(args)) return r;
    for (const LambdaCapture& c : le.captures()) {
      if (c.getCaptureKind() != LCK_ByRef) continue;
      const auto* vd = llvm::cast<VarDecl>(c.getCapturedVar());
      uses.push_back({nullptr, body.written.contains(vd) ? Mode::mutRef : Mode::constRef,
                      Path{vd, {}, vd->getNameAsString()}});
      // Undantaget (STN-17): lambdan initierar vd (localInitialization), ingen bindning före värdet.
      if (aliasCaptures_.contains({&le, vd})) aliasUses_.insert(vd);
    }
    Reason r = checkUses(uses, effectHere, what);
    aliasUses_.clear();
    return r;
  }

  // std::visit(f, v): ett lambdaanrop per alternativ i v.
  Reason visit(const CallExpr& c, bool effectHere) {
    if (auto r = recordCallee(*c.getDirectCallee())) return r;
    if (c.getNumArgs() != 2) return std::string("std::visit with more than one variant");
    const Expr* visitor = c.getArg(0)->IgnoreImplicit();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(visitor)) visitor = m->getSubExpr()->IgnoreImplicit();
    const LambdaExpr* le = dyn_cast<LambdaExpr>(visitor);
    std::string what = "lambda in std::visit";
    if (le != nullptr) {
      if (auto r = captures(*le)) return r;
    } else if (const VarDecl* f = lambdaVar(visitor)) {
      le = lambdas_.at(f);
      what = "lambda '" + f->getNameAsString() + "'";
    } else {
      return std::string("std::visit needs a lambda");
    }
    const Expr* variant = c.getArg(1);
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
        variant->getType().getNonReferenceType()->getAsCXXRecordDecl());
    if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::variant")
      return std::string("std::visit over a non-variant");
    for (const QualType alt : variantAlternatives(*spec)) {
      const CXXMethodDecl* op = callOperatorFor(*le, alt);
      if (op == nullptr) return "no lambda call operator for " + types_.typeName(alt);
      if (auto r = lambdaCall(*op, *le, {variant}, effectHere, what)) return r;
    }
    return std::nullopt;
  }

  TypeRules& types_;
  std::vector<std::string>* collect_ = nullptr;  // --reasons-out, se collectAll
  std::vector<DispatchCall>* dispatchCalls_ = nullptr;
  std::map<std::string, Callee>& callees_;
  UserCodeScan userCode_{types_.context().getSourceManager()};  // STN-67
  const VarDecl* initializing_ = nullptr;  // variabeln vars initierare granskas just nu
  bool viewArgument_ = false;              // inside viewArguments
  std::set<const Expr*> viewArgs_;         // view temporaries viewArguments accepted
  bool viewRangeFor_ = false;              // inside rangeFor's view block
  bool effectOk_ = false;                  // se expr()/effectAllowed()
  std::set<const VarDecl*> outInitStructs_;  // structar utan initierare som skrivs före läsning
  std::set<const Expr*> outArgs_;            // T&-argument som initierar en lokal
  std::map<const VarDecl*, std::string> outInitWhy_;  // varför en struct eller array inte godtas
  bool pureCondition_ = false;             // STN-20: inne i villkoret i en assert
  std::string oneCallWhy_;                 // varför inget enskilt anrop fick rätten
  std::string oneCallSuffix() const { return oneCallWhy_.empty() ? std::string() : " (" + oneCallWhy_ + ")"; }
  const FunctionDecl* postFunction_ = nullptr;  // granskar PORK_POST i den här funktionen
  const ParmVarDecl* postResult_ = nullptr;     // PORK_POST:s resultat
  bool inOld_ = false;                          // inuti PORK_OLD
  const CXXRecordDecl* viewRecord_ = nullptr;  // vytypen vars medlem granskas
  const CXXMethodDecl* viewMethod_ = nullptr;  // medlemmen med S:s form
  ViewInfo viewInfo_;
  std::string viewLabel_;                       // "view U S"
  std::set<const Expr*> effectGranted_;    // STN-85: inre anrop som får ha sidoeffekt (eraseRemove)
  std::map<const VarDecl*, Path> refs_;    // lokala referenser -> vad de är bundna till
  std::map<const BindingDecl*, Path> bindingPaths_;
  std::map<const Stmt*, std::set<const VarDecl*>> liveAfter_;  // se setLiveness
  const FunctionDecl* moveFunction_ = nullptr;                   // STN-96: funktionen vars CFG söks
  std::unique_ptr<AnalysisDeclContextManager> moveCfgManager_;   // äger moveCfg_
  const CFG* moveCfg_ = nullptr;
  TryPaths moveTries_;  // STN-175: try-blocken i moveCfg_
  bool refReturn_ = false;                 // se allowRefReturn
  bool thisReturn_ = false;                // STN-73: return *this som C&
  bool memberRef_ = false;                 // STN-76: T& in i *this
  const VarDecl* argvCopy_ = nullptr;      // STN-187: args(argv, argv + argc) in main
  ArrayPositions positions_;               // STN-191
  std::set<const VarDecl*> roots_;         // STN-188: composition roots
  std::set<const Expr*> rootConstructs_;   // STN-188: their constructor calls
  bool pointerReturn_ = false;             // se allowPointerReturn
  const ParmVarDecl* streamReturn_ = nullptr;  // se allowStreamReturn
  const FunctionDecl* analysed_ = nullptr;          // allowUnassigned
  std::set<const VarDecl*> maybeUnassigned_;        // kan läsas otilldelade (clang)
  std::set<std::pair<const LambdaExpr*, const VarDecl*>> aliasCaptures_;  // pekare/lambda
  std::set<const VarDecl*> aliasUses_;  // pekare/lambda: under lambdaCall
  std::set<const VarDecl*> unassigned_;             // deklarerade utan initierare
  std::set<const VarDecl*> caughtNames_;            // STN-175: hanterarnas undantagsobjekt
  std::set<const UnaryOperator*> addressBeforeAssigned_;  // &x innan x säkert tilldelats (STN-17)
  std::set<const VarDecl*> constantStatics_;        // STN-99: statiska lokala konstanter
  std::set<const VarDecl*> readViews_;              // STN-153: lokal vy ur en const vy, bara läsning
  mutable std::set<const FunctionDecl*> cStringFunctions_;  // every return is a C string source
  mutable std::set<const FunctionDecl*> cStringPending_;
  std::set<const Expr*> readCalls_;        // icke-const anrop vars resultat bara läses (objectMode)
  std::map<const VarDecl*, const LambdaExpr*> lambdas_;  // lokala lambdor
  std::set<const Expr*> lambdaArgs_;       // STN-79: granskade lambdaargument
  std::map<const CXXMethodDecl*, LambdaBody> ownLambdaBodies_;
  std::map<const CXXMethodDecl*, LambdaBody>* lambdaBodies_ = &ownLambdaBodies_;
  std::set<const CXXMethodDecl*> ownActiveLambdas_;
  std::set<const CXXMethodDecl*>* activeLambdas_ = &ownActiveLambdas_;  // lambda bodies being checked
  std::set<const VarDecl*> ownWritten_;
  std::set<const VarDecl*>& written_ = ownWritten_;  // rötter som skrivs (för lambdakroppar)
  Effects* effects_ = nullptr;  // STN-109
};



}  // namespace

namespace {

class UnassignedUses : public UninitVariablesHandler {
 public:
  std::set<const VarDecl*> vars;
  void handleUseOfUninitVariable(const VarDecl* vd, const UninitUse&) override { vars.insert(vd); }
  void handleSelfInit(const VarDecl* vd) override { vars.insert(vd); }
};

// Lokala variabler i fd som kan läsas innan de tilldelats, på någon väg
// (clangs analys bakom -Wuninitialized/-Wsometimes-uninitialized). nullopt om
// CFG:n inte kunde byggas: då krävs en initierare för varje lokal.
std::optional<std::set<const VarDecl*>> maybeUnassignedLocals(const FunctionDecl& fd) {
  if (!fd.hasBody()) return std::nullopt;
  AnalysisDeclContextManager mgr(fd.getASTContext());
  mgr.getCFGBuildOptions().setAllAlwaysAdd();
  AnalysisDeclContext* ac = mgr.getContext(&fd);
  CFG* cfg = ac != nullptr ? ac->getCFG() : nullptr;
  if (cfg == nullptr) return std::nullopt;
  prepareCfg(*cfg);
  UnassignedUses handler;
  UninitVariablesAnalysisStats stats{};
  runUninitializedVariablesAnalysis(fd, *cfg, *ac, handler, stats);
  return std::move(handler.vars);
}

// STN-17: `&x` för en lokal utan initierare där x inte säkert är tilldelad på
// varje väg dit. clangs analys räknar `&x` (och `&x` till en `T*`-parameter)
// som en möjlig initiering och slutar sedan följa x; det gör en pekare
// till ett oinitierat värde (MSan) möjlig. Framåt i CFG:n: tilldelade = snittet
// över föregångarna, `x = ...` tilldelar. nullopt om CFG:n inte kunde byggas.
std::optional<std::set<const UnaryOperator*>> addressBeforeAssigned(const FunctionDecl& fd) {
  if (!fd.hasBody()) return std::nullopt;
  AnalysisDeclContextManager mgr(fd.getASTContext());
  mgr.getCFGBuildOptions().setAllAlwaysAdd();
  AnalysisDeclContext* ac = mgr.getContext(&fd);
  CFG* cfg = ac != nullptr ? ac->getCFG() : nullptr;
  if (cfg == nullptr) return std::nullopt;
  prepareCfg(*cfg);
  auto local = [&](const Expr* e) -> const VarDecl* {
    const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParens());
    const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    if (vd == nullptr || !vd->hasLocalStorage() || isa<ParmVarDecl>(vd) || vd->getInit() != nullptr) return nullptr;
    return vd;
  };
  using Set = std::set<const VarDecl*>;
  std::map<const CFGBlock*, Set> out;  // saknas = alla (topp)
  std::set<const UnaryOperator*> found;
  // STN-17: `&x` i memset över hela x läses inte (memset skriver x).
  std::set<const UnaryOperator*> memsetAddresses;
  std::function<void(const Stmt*)> memsets = [&](const Stmt* st) {
    if (st == nullptr) return;
    if (const auto* c = dyn_cast<CallExpr>(st); c != nullptr && wholeWrite(*c))
      for (unsigned i = 0; i < 2; ++i)  // memcpy: `&y` läses, STN-17 kräver att y har ett värde
        if (const auto* u = dyn_cast<UnaryOperator>(c->getArg(i)->IgnoreParenImpCasts())) memsetAddresses.insert(u);
    for (const Stmt* k : st->children()) memsets(k);
  };
  memsets(fd.getBody());
  auto transfer = [&](const CFGBlock& b, Set s, bool record) {
    for (const CFGElement& el : b) {
      auto cs = el.getAs<CFGStmt>();
      if (!cs) continue;
      const Stmt* st = cs->getStmt();
      if (const auto* bo = dyn_cast<BinaryOperator>(st); bo != nullptr && bo->getOpcode() == BO_Assign)
        if (const VarDecl* vd = local(bo->getLHS())) s.insert(vd);
      if (const auto* c = dyn_cast<CallExpr>(st))  // STN-17: memset över hela x tilldelar x
        if (auto m = wholeWrite(*c)) s.insert(m->first);
      if (const auto* u = dyn_cast<UnaryOperator>(st); record && u != nullptr && u->getOpcode() == UO_AddrOf &&
                                                       !memsetAddresses.contains(u))
        if (const VarDecl* vd = local(u->getSubExpr()); vd != nullptr && !s.contains(vd)) found.insert(u);
    }
    return s;
  };
  auto in = [&](const CFGBlock& b) -> std::optional<Set> {
    if (&b == &cfg->getEntry()) return Set{};
    std::optional<Set> s;
    for (const CFGBlock::AdjacentBlock& p : b.preds()) {
      const CFGBlock* pb = p.getReachableBlock();
      if (pb == nullptr) continue;
      auto it = out.find(pb);
      if (it == out.end()) continue;  // topp
      if (!s) s = it->second;
      else std::erase_if(*s, [&](const VarDecl* v) { return !it->second.contains(v); });
    }
    return s;  // nullopt = ingen föregångare sedd än (topp)
  };
  const auto* order = ac->getAnalysis<PostOrderCFGView>();
  if (order == nullptr) return std::nullopt;
  for (bool changed = true; changed;) {
    changed = false;
    for (const CFGBlock* b : *order) {
      std::optional<Set> s = in(*b);
      if (!s) continue;
      Set o = transfer(*b, std::move(*s), false);
      auto it = out.find(b);
      if (it == out.end() || it->second != o) {
        out[b] = std::move(o);
        changed = true;
      }
    }
  }
  for (const CFGBlock* b : *order)
    if (std::optional<Set> s = in(*b)) transfer(*b, std::move(*s), true);
  return found;
}

// STN-17: skrivs varje del av en variabel innan den läses?
// Delarna: "" för en skalär, fälten för en struct med bara skalära fält (inga
// baser, ingen union). Andra typer följs inte (nullopt).
std::optional<std::set<std::string>> initParts(QualType t) {
  t = t.getCanonicalType().getUnqualifiedType();
  if (t->isIntegralOrEnumerationType() || t->isRealFloatingType()) return std::set<std::string>{""};
  // En array av skalärer är en del; bara en loop som fyller den (eller
  // ett T&-argument) skriver den.
  if (const auto* at = dyn_cast<ConstantArrayType>(t.getTypePtr())) {
    QualType e = at->getElementType();
    if (!e.isConstQualified() && (e->isIntegralOrEnumerationType() || e->isRealFloatingType()))
      return std::set<std::string>{""};
    return std::nullopt;
  }
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return std::nullopt;
  rd = rd->getDefinition();
  if (rd->isUnion() || rd->getNumBases() != 0 || rd->isPolymorphic() || !rd->isTriviallyCopyable() || rd->field_empty())
    return std::nullopt;
  std::set<std::string> out;
  for (const FieldDecl* f : rd->fields()) {
    QualType ft = f->getType();
    if (!(ft->isIntegralOrEnumerationType() || ft->isRealFloatingType()) || ft.isConstQualified()) return std::nullopt;
    out.insert(f->getNameAsString());
  }
  return out;
}

// Ett anrop av egen kod där argumentet arg binds direkt till en parameter
// `T&` (T utan const, samma typ som variabeln): parameterns index, annars nullopt.
std::optional<unsigned> outArgument(const CallExpr& c, const Expr* arg, QualType varType) {
  if (isa<CXXOperatorCallExpr>(c)) return std::nullopt;
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || fd->getASTContext().getSourceManager().isInSystemHeader(fd->getLocation())) return std::nullopt;
  if (const auto* md = dyn_cast<CXXMethodDecl>(fd); md != nullptr && md->isVirtual()) return std::nullopt;
  for (unsigned i = 0; i < c.getNumArgs() && i < fd->getNumParams(); ++i) {
    if (c.getArg(i) != arg) continue;
    QualType pt = fd->getParamDecl(i)->getType();
    const auto* ref = pt->getAs<LValueReferenceType>();
    if (ref == nullptr || ref->getPointeeType().isConstQualified()) return std::nullopt;
    ASTContext& ctx = fd->getASTContext();
    if (!ctx.hasSameUnqualifiedType(ref->getPointeeType(), varType.getNonReferenceType())) return std::nullopt;
    return i;
  }
  return std::nullopt;
}

struct InitTarget {
  std::set<std::string> parts;
  bool local = false;  // lokal utan initierare (anroparen); annars en parameter
};

struct OutArg {
  const DeclRefExpr* ref;
  const CallExpr* call;
  unsigned index;
  bool written;  // variabeln var redan helt skriven: inget krav på den anropade
};

struct InitResult {
  std::map<const VarDecl*, std::string> violation;  // första användningen före skrivning
  std::set<const VarDecl*> unwrittenAtExit;          // någon del oskriven vid utgången
  std::vector<OutArg> outArgs;                       // lokal som T&-argument där den inte är skriven
  std::set<const VarDecl*> byLoop;                   // skrivs av en loop som alltid går
  // Undantaget (STN-17): skalärer som får sitt värde genom en lokal pekare (`int* p =
  // &x; *p = 1;`, adressen `&x`) eller genom en const lokal lambda som fångar
  // dem med `&` och skriver dem på varje väg (fångsten). Gäller bara om x
  // saknar violation.
  std::map<const VarDecl*, std::set<const UnaryOperator*>> viaPointer;
  std::map<const VarDecl*, std::set<const LambdaExpr*>> viaLambda;
  bool cfg = true;
};

// Framåt i CFG:n: skrivna delar = snittet över föregångarna. En skrivning är
// `v = e` (hela, skalär), `v.f = e` (fältet) och, för en lokal, ett T&-argument
// till egen kod (outArgument; om det håller avgör den anropades paramInit).
// Allt annat som nämner v (en läsning, `v += 1`, `++v`, ett annat argument, en
// lambdafångst) kräver att det det når är skrivet. En lokals deklaration nollar.
// Nämner s variabeln v (också i en lambda)?
bool mentions(const Stmt* s, const VarDecl* v) {
  if (s == nullptr) return false;
  if (const auto* d = dyn_cast<DeclRefExpr>(s); d != nullptr && d->getDecl() == v) return true;
  if (const auto* le = dyn_cast<LambdaExpr>(s)) {
    for (const LambdaCapture& c : le->captures())
      if (c.capturesVariable() && c.getCapturedVar() == v) return true;
    return mentions(le->getBody(), v);
  }
  return std::ranges::any_of(s->children(), [&](const Stmt* k) { return mentions(k, v); });
}

// Kan s lämna loopvarvet eller loopen (break, continue, return, goto, throw)?
bool mayJump(const Stmt* s) {
  if (s == nullptr || isa<LambdaExpr>(s)) return false;
  if (isa<BreakStmt, ContinueStmt, ReturnStmt, GotoStmt, IndirectGotoStmt, CXXThrowExpr, CoreturnStmt>(s)) return true;
  return std::ranges::any_of(s->children(), [](const Stmt* k) { return mayJump(k); });
}

// i förekommer i s bara som en läsning (lvalue-till-rvalue).
bool onlyRead(const Stmt* s, const VarDecl* i) {
  if (s == nullptr) return true;
  if (const auto* c = dyn_cast<ImplicitCastExpr>(s); c != nullptr && c->getCastKind() == CK_LValueToRValue)
    if (const auto* d = dyn_cast<DeclRefExpr>(c->getSubExpr()->IgnoreParens()); d != nullptr && d->getDecl() == i)
      return true;
  if (const auto* d = dyn_cast<DeclRefExpr>(s); d != nullptr && d->getDecl() == i) return false;
  if (const auto* le = dyn_cast<LambdaExpr>(s)) {
    for (const LambdaCapture& c : le->captures())
      if (c.capturesVariable() && c.getCapturedVar() == i && c.getCaptureKind() == LCK_ByRef) return false;
    return onlyRead(le->getBody(), i);
  }
  return std::ranges::all_of(s->children(), [&](const Stmt* k) { return onlyRead(k, i); });
}

// `for (int i = c0; i < c1; ++i)` (eller `<=`, `i++`) med heltals-
// konstanter c0 < c1 (c0 <= c1 för `<=`) och i bara läst i kroppen går minst
// ett varv. Står en tilldelning `x = e` (x en skalär) eller `a[i] = e` (a en
// array med N element, c0 == 0, gränsen N) överst i kroppen, utan hopp och
// utan att x eller a nämns före den eller i e (a inte alls i loopen utom
// där, och inget hopp alls i kroppen), är variabeln skriven efter loopen. Den räknas då som skriven redan
// vid loopens initiering: inget läser den i loopen före tilldelningen.
std::set<const VarDecl*> loopWrites(const ForStmt& f, const std::map<const VarDecl*, InitTarget>& targets,
                                    ASTContext& ctx) {
  std::set<const VarDecl*> out;
  const auto* ds = dyn_cast_or_null<DeclStmt>(f.getInit());
  const auto* i = ds != nullptr && ds->isSingleDecl() ? dyn_cast<VarDecl>(ds->getSingleDecl()) : nullptr;
  if (i == nullptr || !i->getType()->isIntegerType() || i->getInit() == nullptr || f.getConditionVariable() != nullptr)
    return out;
  std::optional<llvm::APSInt> c0 = i->getInit()->getIntegerConstantExpr(ctx);
  const auto* cond = dyn_cast_or_null<BinaryOperator>(f.getCond() != nullptr ? f.getCond()->IgnoreParenImpCasts() : nullptr);
  if (!c0 || cond == nullptr || (cond->getOpcode() != BO_LT && cond->getOpcode() != BO_LE)) return out;
  const auto* lhs = dyn_cast<DeclRefExpr>(cond->getLHS()->IgnoreParenImpCasts());
  std::optional<llvm::APSInt> c1 = cond->getRHS()->getIntegerConstantExpr(ctx);
  if (lhs == nullptr || lhs->getDecl() != i || !c1) return out;
  int64_t lo = c0->getExtValue(), hi = c1->getExtValue();
  bool lessThan = cond->getOpcode() == BO_LT;
  if (lessThan ? !(lo < hi) : !(lo <= hi)) return out;
  const auto* inc = dyn_cast_or_null<UnaryOperator>(f.getInc() != nullptr ? f.getInc()->IgnoreParens() : nullptr);
  const auto* incVar = inc != nullptr && inc->isIncrementOp() ? dyn_cast<DeclRefExpr>(inc->getSubExpr()->IgnoreParens()) : nullptr;
  if (incVar == nullptr || incVar->getDecl() != i || !onlyRead(f.getBody(), i)) return out;
  std::vector<const Stmt*> body;
  if (const auto* cs = dyn_cast_or_null<CompoundStmt>(f.getBody())) body.assign(cs->body_begin(), cs->body_end());
  else if (f.getBody() != nullptr) body.push_back(f.getBody());
  for (std::size_t k = 0; k < body.size(); ++k) {
    const auto* e = dyn_cast<Expr>(body[k]);
    const auto* bo = e != nullptr ? dyn_cast<BinaryOperator>(e->IgnoreParens()) : nullptr;
    if (bo != nullptr && bo->getOpcode() == BO_Assign) {
      const Expr* l = bo->getLHS()->IgnoreParens();
      const VarDecl* v = nullptr;
      bool ok = false;
      if (const auto* d = dyn_cast<DeclRefExpr>(l)) {
        v = dyn_cast<VarDecl>(d->getDecl());
        ok = v != nullptr && targets.contains(v) && !v->getType()->getAsArrayTypeUnsafe() &&
             targets.at(v).parts == std::set<std::string>{""};
      } else if (const auto* as = dyn_cast<ArraySubscriptExpr>(l)) {
        const auto* base = dyn_cast<DeclRefExpr>(as->getBase()->IgnoreParenImpCasts());
        const auto* idx = dyn_cast<DeclRefExpr>(as->getIdx()->IgnoreParenImpCasts());
        v = base != nullptr ? dyn_cast<VarDecl>(base->getDecl()) : nullptr;
        const auto* at = v != nullptr ? ctx.getAsConstantArrayType(v->getType().getNonReferenceType()) : nullptr;
        if (at != nullptr && targets.contains(v) && idx != nullptr && idx->getDecl() == i) {
          int64_t n = static_cast<int64_t>(at->getSize().getZExtValue());
          ok = lo == 0 && (lessThan ? hi == n : hi == n - 1);
          // a nämns bara här i loopen.
          int count = 0;
          std::function<void(const Stmt*)> c = [&](const Stmt* x) {
            if (x == nullptr) return;
            if (const auto* d = dyn_cast<DeclRefExpr>(x); d != nullptr && d->getDecl() == v) ++count;
            if (const auto* le = dyn_cast<LambdaExpr>(x)) {
              for (const LambdaCapture& cap : le->captures())
                if (cap.capturesVariable() && cap.getCapturedVar() == v) count += 2;
              c(le->getBody());
              return;
            }
            for (const Stmt* y : x->children()) c(y);
          };
          c(&f);
          // Varje varv ska nå tilldelningen och loopen gå till slutet: inget
          // hopp någonstans i kroppen (ett break efter tilldelningen lämnar resten).
          ok = ok && count == 1 && !mayJump(f.getBody());
        }
      }
      if (ok && !mentions(bo->getRHS(), v) && !mentions(f.getCond(), v) && !mentions(f.getInc(), v) &&
          std::ranges::none_of(body.begin(), body.begin() + static_cast<std::ptrdiff_t>(k),
                               [&](const Stmt* p) { return mentions(p, v); }))
        out.insert(v);
    }
    if (mayJump(body[k])) break;  // efter ett möjligt hopp: inte säkert varje varv
  }
  return out;
}

// Ett anrop som std.txt säger fyller sitt intervall (`fills`) över
// hela arrayen a: `std::fill(std::begin(a), std::end(a), v)` eller
// `std::ranges::fill(a, v)`. Ger a och namnen på a i intervallet.
std::optional<std::pair<const VarDecl*, std::vector<const DeclRefExpr*>>> fillsWhole(
    const CallExpr& c, const std::map<const VarDecl*, InitTarget>& targets, const LoanSummaries* lib) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (lib == nullptr || fd == nullptr || !fd->getASTContext().getSourceManager().isInSystemHeader(fd->getLocation()))
    return std::nullopt;
  LoanRule rule = libraryRule(*lib, fd);
  if (rule.origin.empty() || !rule.fills) return std::nullopt;
  unsigned off = 0;  // niebloid: operator() på objektet std::ranges::fill
  if (const auto* md = dyn_cast<CXXMethodDecl>(fd); md != nullptr && md->isInstance() && isa<CXXOperatorCallExpr>(c)) off = 1;
  auto array = [&](const Expr* e) -> const DeclRefExpr* {
    const auto* d = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
    const auto* v = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
    return v != nullptr && targets.contains(v) && v->getType().getNonReferenceType()->isConstantArrayType() ? d : nullptr;
  };
  auto ends = [&](const Expr* e, const char* name) -> const DeclRefExpr* {
    const auto* call = dyn_cast<CallExpr>(e->IgnoreParenImpCasts());
    const FunctionDecl* f = call != nullptr ? call->getDirectCallee() : nullptr;
    if (f == nullptr || call->getNumArgs() != 1 || f->getQualifiedNameAsString() != name) return nullptr;
    return array(call->getArg(0));
  };
  if (c.getNumArgs() < off + 1) return std::nullopt;
  // Intervallformen (range,...): första argumentet är arrayen själv.
  if (const DeclRefExpr* d = array(c.getArg(off)))
    return std::pair{cast<VarDecl>(d->getDecl()), std::vector<const DeclRefExpr*>{d}};
  // Iteratorformen: interval(0,1) är [std::begin(a), std::end(a)).
  if (c.getNumArgs() < off + 2 || std::ranges::find(rule.intervals, std::pair<unsigned, unsigned>{0, 1}) == rule.intervals.end())
    return std::nullopt;
  const DeclRefExpr* b = ends(c.getArg(off), "std::begin");
  const DeclRefExpr* e = ends(c.getArg(off + 1), "std::end");
  if (b == nullptr || e == nullptr || b->getDecl() != e->getDecl()) return std::nullopt;
  return std::pair{cast<VarDecl>(b->getDecl()), std::vector<const DeclRefExpr*>{b, e}};
}

InitResult initialization(const FunctionDecl& fd, const std::map<const VarDecl*, InitTarget>& targets,
                          const LoanSummaries* lib) {
  InitResult res;
  if (targets.empty()) return res;
  AnalysisDeclContextManager mgr(fd.getASTContext());
  mgr.getCFGBuildOptions().setAllAlwaysAdd();
  AnalysisDeclContext* ac = mgr.getContext(&fd);
  CFG* cfg = ac != nullptr ? ac->getCFG() : nullptr;
  const auto* order = ac != nullptr ? ac->getAnalysis<PostOrderCFGView>() : nullptr;
  if (cfg == nullptr || order == nullptr) {
    res.cfg = false;
    return res;
  }
  prepareCfg(*cfg);
  ParentMap& pm = ac->getParentMap();
  std::map<const DeclStmt*, std::set<const VarDecl*>> loopInit;
  std::map<const CallExpr*, const VarDecl*> fillCalls;
  std::set<const DeclRefExpr*> fillRefs;
  std::function<void(const Stmt*)> loops = [&](const Stmt* st) {
    if (st == nullptr || isa<LambdaExpr>(st)) return;
    if (const auto* c = dyn_cast<CallExpr>(st)) {
      if (auto w = fillsWhole(*c, targets, lib)) {
        fillCalls[c] = w->first;
        fillRefs.insert(w->second.begin(), w->second.end());
      } else if (auto m = wholeWrite(*c); m && targets.contains(m->first)) {  // STN-17: memset, memcpy
        fillCalls[c] = m->first;
        fillRefs.insert(m->second);
      }
    }
    if (const auto* f = dyn_cast<ForStmt>(st))
      if (auto w = loopWrites(*f, targets, fd.getASTContext()); !w.empty()) {
        loopInit[cast<DeclStmt>(f->getInit())] = w;
        res.byLoop.insert(w.begin(), w.end());
      }
    for (const Stmt* k : st->children()) loops(k);
  };
  loops(fd.getBody());
  auto up = [&](const Stmt* s) {
    const Stmt* p = pm.getParent(s);
    while (p != nullptr && (isa<ParenExpr>(p) || (isa<ImplicitCastExpr>(p) && cast<ImplicitCastExpr>(p)->getCastKind() == CK_NoOp))) {
      s = p;
      p = pm.getParent(p);
    }
    return std::pair{s, p};
  };
  // STN-17, ett medvetet undantag: två snäva former där en lokal skalär x utan
  // initierare får sitt värde. Pekaren eller lambdan skriver x på varje väg
  // innan x läses, och det kontrollerar analysen av oinitierade värden.
  //  - `T* p = &x;` med p en lokal pekare som bara används som `*p = e` och
  //    som läsningen `*p` (inte pekas om, kopieras, skickas eller fångas).
  //  - `const auto f = [&x] { ... };` som bara anropas direkt (`f()`), och
  //    vars kropp skriver x på varje väg innan den läser den.
  // Allt annat som nämner p eller f gör att formen inte gäller.
  std::map<const VarDecl*, const VarDecl*> pointerTo;            // p -> x
  std::map<const VarDecl*, const LambdaExpr*> lambdaOf;          // f -> lambdan
  std::map<const LambdaExpr*, std::set<const VarDecl*>> lambdaInits;  // lambdan -> x den skriver
  std::set<const Expr*> aliasRefs;                                // x i `&x` och i fångsten
  std::map<const UnaryOperator*, const VarDecl*> addrOf;
  auto scalarTarget = [&](const Expr* e) -> const VarDecl* {
    const auto* d = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
    const auto* v = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
    return v != nullptr && targets.contains(v) && targets.at(v).local && targets.at(v).parts == std::set<std::string>{""} &&
                   !v->getType()->isArrayType()
               ? v
               : nullptr;
  };
  // Varje förekomst av v i kroppen klarar `ok`; ingen i en lambda.
  auto usesOnly = [&](const VarDecl* v, const std::function<bool(const DeclRefExpr*)>& ok) {
    bool good = true;
    std::function<void(const Stmt*, bool)> walk = [&](const Stmt* st, bool inLambda) {
      if (st == nullptr || !good) return;
      if (const auto* le = dyn_cast<LambdaExpr>(st)) {
        for (const LambdaCapture& c : le->captures())
          if (c.capturesVariable() && c.getCapturedVar() == v) good = false;
        walk(le->getBody(), true);
        return;
      }
      if (const auto* d = dyn_cast<DeclRefExpr>(st); d != nullptr && d->getDecl() == v && (inLambda || !ok(d))) good = false;
      for (const Stmt* k : st->children()) walk(k, inLambda);
    };
    walk(fd.getBody(), false);
    return good;
  };
  std::function<void(const Stmt*)> aliases = [&](const Stmt* st) {
    if (st == nullptr || isa<LambdaExpr>(st)) return;
    if (const auto* ds = dyn_cast<DeclStmt>(st); ds != nullptr && ds->isSingleDecl())
      if (const auto* v = dyn_cast<VarDecl>(ds->getSingleDecl()); v != nullptr && v->hasLocalStorage() && v->getInit() != nullptr) {
        const Expr* init = v->getInit()->IgnoreParenImpCasts();
        const auto* addr = dyn_cast<UnaryOperator>(init);
        if (v->getType()->isPointerType() && addr != nullptr && addr->getOpcode() == UO_AddrOf)
          if (const VarDecl* x = scalarTarget(addr->getSubExpr());
              x != nullptr && usesOnly(v, [&](const DeclRefExpr* d) {
                // p bara som operanden till `*`, och `*p` skrivs med = eller läses.
                auto [pc, pp] = up(d);
                const auto* cast = dyn_cast_or_null<ImplicitCastExpr>(pp);
                const Stmt* deref = cast != nullptr && cast->getCastKind() == CK_LValueToRValue ? up(cast).second : nullptr;
                const auto* u = dyn_cast_or_null<UnaryOperator>(deref);
                if (u == nullptr || u->getOpcode() != UO_Deref) return false;
                auto [uc, upar] = up(u);
                if (const auto* bo = dyn_cast_or_null<BinaryOperator>(upar);
                    bo != nullptr && bo->getOpcode() == BO_Assign && bo->getLHS()->IgnoreParens() == uc)
                  return true;
                const auto* rd = dyn_cast_or_null<ImplicitCastExpr>(upar);
                return rd != nullptr && rd->getCastKind() == CK_LValueToRValue;
              })) {
            pointerTo[v] = x;
            aliasRefs.insert(addr->getSubExpr()->IgnoreParens());
            addrOf[addr] = x;
          }
        const auto* le = dyn_cast<LambdaExpr>(v->getInit()->IgnoreImplicit());
        if (le != nullptr && v->getType().isConstQualified() && !le->isMutable() &&
            usesOnly(v, [&](const DeclRefExpr* d) {
              // f bara som objektet i ett direkt anrop `f(...)`.
              auto [fc, fp] = up(d);
              const auto* oc = dyn_cast_or_null<CXXOperatorCallExpr>(fp);
              return oc != nullptr && oc->getOperator() == OO_Call && oc->getNumArgs() >= 1 &&
                     oc->getArg(0)->IgnoreParenImpCasts() == d;
            })) {
          std::map<const VarDecl*, InitTarget> inner;
          for (const LambdaCapture& c : le->captures())
            if (c.capturesVariable() && c.getCaptureKind() == LCK_ByRef)
              if (const auto* x = dyn_cast<VarDecl>(c.getCapturedVar()); x != nullptr && targets.contains(x) &&
                                                                       targets.at(x).local &&
                                                                       targets.at(x).parts == std::set<std::string>{""} &&
                                                                       !x->getType()->isArrayType())
                inner[x] = {{""}, false};
          if (!inner.empty()) {
            InitResult body = initialization(*le->getCallOperator(), inner, lib);
            for (const auto& [x, t] : inner)
              if (body.cfg && !body.violation.contains(x) && !body.unwrittenAtExit.contains(x)) {
                lambdaOf[v] = le;
                lambdaInits[le].insert(x);
              }
          }
        }
      }
    for (const Stmt* k : st->children()) aliases(k);
  };
  if (std::ranges::any_of(targets, [](const auto& t) { return t.second.local; })) aliases(fd.getBody());
  // Fångstens initierare (`x` i `[&x]`) i en sådan lambda läser inget.
  for (const auto& [le, xs] : lambdaInits)
    for (const Expr* ci : le->capture_inits())
      if (const auto* d = ci != nullptr ? dyn_cast<DeclRefExpr>(ci->IgnoreParenImpCasts()) : nullptr;
          d != nullptr && xs.contains(dyn_cast<VarDecl>(d->getDecl())))
        aliasRefs.insert(d);
  auto target = [&](const Expr* e) -> const VarDecl* {
    const auto* d = dyn_cast<DeclRefExpr>(e->IgnoreParens());
    const auto* v = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
    return v != nullptr && targets.contains(v) ? v : nullptr;
  };
  using Part = std::pair<const VarDecl*, std::string>;
  using Set = std::set<Part>;
  auto all = [&](Set& s, const VarDecl* v) {
    for (const std::string& p : targets.at(v).parts) s.insert({v, p});
  };
  auto has = [&](const Set& s, const VarDecl* v) {
    return std::ranges::all_of(targets.at(v).parts, [&](const std::string& p) { return s.contains({v, p}); });
  };
  std::map<const CFGBlock*, Set> out;
  auto transfer = [&](const CFGBlock& b, Set s, bool record) {
    for (const CFGElement& el : b) {
      auto cs = el.getAs<CFGStmt>();
      if (!cs) continue;
      const Stmt* st = cs->getStmt();
      if (const auto* ds = dyn_cast<DeclStmt>(st))
        for (const Decl* d : ds->decls())
          if (const auto* v = dyn_cast<VarDecl>(d); v != nullptr && targets.contains(v))
            std::erase_if(s, [&](const Part& p) { return p.first == v; });
      if (const auto* ds = dyn_cast<DeclStmt>(st))
        if (auto it = loopInit.find(ds); it != loopInit.end())
          for (const VarDecl* v : it->second) all(s, v);
      if (const auto* le = dyn_cast<LambdaExpr>(st))
        for (const LambdaCapture& c : le->captures())
          if (c.capturesVariable())
            if (const auto* v = dyn_cast<VarDecl>(c.getCapturedVar()); v != nullptr && targets.contains(v) && record &&
                                                                     !res.violation.contains(v)) {
              if (auto it = lambdaInits.find(le); it != lambdaInits.end() && it->second.contains(v)) {
                res.viaLambda[v].insert(le);  // pekare/lambda: anropet skriver v
                continue;
              }
              res.violation[v] = "is captured by a lambda";
            }
      // Undantaget (STN-17): `f()` för en sådan lambda skriver det den initierar.
      if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(st); oc != nullptr && oc->getOperator() == OO_Call && oc->getNumArgs() >= 1)
        if (const auto* d = dyn_cast<DeclRefExpr>(oc->getArg(0)->IgnoreParenImpCasts()))
          if (auto it = lambdaOf.find(dyn_cast<VarDecl>(d->getDecl())); it != lambdaOf.end())
            for (const VarDecl* x : lambdaInits.at(it->second)) all(s, x);
      // Undantaget (STN-17): `*p = e` skriver x; `*p` läst kräver att x är skriven.
      if (const auto* bo = dyn_cast<BinaryOperator>(st); bo != nullptr && bo->getOpcode() == BO_Assign)
        if (const auto* u = dyn_cast<UnaryOperator>(bo->getLHS()->IgnoreParens()); u != nullptr && u->getOpcode() == UO_Deref)
          if (const auto* d = dyn_cast<DeclRefExpr>(u->getSubExpr()->IgnoreParenImpCasts()))
            if (auto it = pointerTo.find(dyn_cast<VarDecl>(d->getDecl())); it != pointerTo.end()) all(s, it->second);
      if (const auto* c = dyn_cast<ImplicitCastExpr>(st); c != nullptr && c->getCastKind() == CK_LValueToRValue)
        if (const auto* u = dyn_cast<UnaryOperator>(c->getSubExpr()->IgnoreParens()); u != nullptr && u->getOpcode() == UO_Deref)
          if (const auto* d = dyn_cast<DeclRefExpr>(u->getSubExpr()->IgnoreParenImpCasts()))
            if (auto it = pointerTo.find(dyn_cast<VarDecl>(d->getDecl()));
                it != pointerTo.end() && record && !has(s, it->second) && !res.violation.contains(it->second))
              res.violation[it->second] = "reads '" + it->second->getNameAsString() + "' through '" +
                                          d->getDecl()->getNameAsString() + "' before writing it";
      if (const auto* u = dyn_cast<UnaryOperator>(st); u != nullptr && record && addrOf.contains(u))
        res.viaPointer[addrOf.at(u)].insert(u);
      if (const auto* bo = dyn_cast<BinaryOperator>(st); bo != nullptr && bo->getOpcode() == BO_Assign) {
        const Expr* lhs = bo->getLHS()->IgnoreParens();
        if (const VarDecl* v = target(lhs); v != nullptr && targets.at(v).parts.contains("")) all(s, v);
        if (const auto* m = dyn_cast<MemberExpr>(lhs); m != nullptr && !m->isArrow())
          if (const VarDecl* v = target(m->getBase()))
            s.insert({v, m->getMemberDecl()->getNameAsString()});
      }
      if (const auto* call = dyn_cast<CallExpr>(st); call != nullptr && fillCalls.contains(call))
        all(s, fillCalls.at(call));
      if (const auto* call = dyn_cast<CallExpr>(st))
        for (const Expr* a : call->arguments())
          if (const VarDecl* v = target(a); v != nullptr && targets.at(v).local)
            if (outArgument(*call, a, v->getType())) {
              if (record)
                res.outArgs.push_back(
                    {cast<DeclRefExpr>(a->IgnoreParens()), call, *outArgument(*call, a, v->getType()), has(s, v)});
              all(s, v);
            }
      const auto* d = dyn_cast<DeclRefExpr>(st);
      const VarDecl* v = d != nullptr ? target(d) : nullptr;
      if (v == nullptr || fillRefs.contains(d)) continue;  // intervallet i en fill läses inte
      if (aliasRefs.contains(d)) continue;                // pekare/lambda: `&x`, fångsten `[&x]`
      auto [child, parent] = up(d);
      // Skrivningar och utargument hanteras vid sin förälder ovan.
      if (const auto* bo = dyn_cast_or_null<BinaryOperator>(parent);
          bo != nullptr && bo->getOpcode() == BO_Assign && bo->getLHS()->IgnoreParens() == child &&
          targets.at(v).parts.contains(""))
        continue;
      if (const auto* call = dyn_cast_or_null<CallExpr>(parent); call != nullptr && targets.at(v).local)
        if (std::ranges::any_of(call->arguments(), [&](const Expr* a) { return a == child; }) &&
            outArgument(*call, cast<Expr>(child), v->getType()))
          continue;
      std::set<std::string> needed = targets.at(v).parts;
      if (const auto* m = dyn_cast_or_null<MemberExpr>(parent); m != nullptr && !m->isArrow()) {
        auto [mchild, mparent] = up(m);
        std::string field = m->getMemberDecl()->getNameAsString();
        if (const auto* bo = dyn_cast_or_null<BinaryOperator>(mparent);
            bo != nullptr && bo->getOpcode() == BO_Assign && bo->getLHS()->IgnoreParens() == mchild)
          continue;  // v.f = e
        if (const auto* c = dyn_cast_or_null<ImplicitCastExpr>(mparent); c != nullptr && c->getCastKind() == CK_LValueToRValue)
          needed = {field};
      }
      bool ok = std::ranges::all_of(needed, [&](const std::string& p) { return s.contains({v, p}); });
      // STN-17 (memset): en struct som följs som en enda del ("") är skriven
      // helt; läsningen av ett fält i den är då också skriven.
      if (!ok && targets.at(v).parts.contains("") && s.contains({v, ""})) ok = true;
      // `a[k] = e` utanför en loop som fyller a skriver ett element.
      if (const auto* c = dyn_cast_or_null<ImplicitCastExpr>(parent);
          !ok && record && !res.violation.contains(v) && c != nullptr && c->getCastKind() == CK_ArrayToPointerDecay)
        if (const auto* as = dyn_cast_or_null<ArraySubscriptExpr>(up(c).second))
          if (const auto* bo = dyn_cast_or_null<BinaryOperator>(up(as).second);
              bo != nullptr && bo->getOpcode() == BO_Assign && bo->getLHS()->IgnoreParens() == up(as).first)
            res.violation[v] = "writes single elements of '" + v->getNameAsString() +
                               "' (only a loop that fills it counts)";
      // STN-17: en memset som inte skriver hela v (fel storlek).
      if (!ok && record && !res.violation.contains(v)) {
        const Stmt* x = child;
        const Stmt* above = parent;
        while (above != nullptr && (isa<ImplicitCastExpr, ParenExpr>(above) ||
                                    (isa<UnaryOperator>(above) && cast<UnaryOperator>(above)->getOpcode() == UO_AddrOf))) {
          auto next = up(cast<Expr>(above));
          x = next.first;
          above = next.second;
        }
        if (const auto* call = dyn_cast_or_null<CallExpr>(above);
            call != nullptr && byteFunction(*call) && call->getArg(0) == x)
          res.violation[v] = "writes only part of '" + v->getNameAsString() + "' with " +
                             call->getDirectCallee()->getName().str() + " (the size shall be sizeof " +
                             v->getNameAsString() + " or sizeof(T) of its type; STN-17, " +
                             call->getDirectCallee()->getName().str() + " of a whole object)";
      }
      if (!ok && record && !res.violation.contains(v)) {
        std::string what = needed.size() == 1 && !needed.begin()->empty() ? "'" + v->getNameAsString() + "." + *needed.begin() + "'"
                                                                          : "'" + v->getNameAsString() + "'";
        res.violation[v] = "reads " + what + " before writing it";
      }
    }
    return s;
  };
  auto in = [&](const CFGBlock& b) -> std::optional<Set> {
    if (&b == &cfg->getEntry()) return Set{};
    std::optional<Set> s;
    for (const CFGBlock::AdjacentBlock& p : b.preds()) {
      const CFGBlock* pb = p.getReachableBlock();
      if (pb == nullptr) continue;
      auto it = out.find(pb);
      if (it == out.end()) continue;
      if (!s) s = it->second;
      else std::erase_if(*s, [&](const Part& x) { return !it->second.contains(x); });
    }
    return s;
  };
  for (bool changed = true; changed;) {
    changed = false;
    for (const CFGBlock* b : *order) {
      std::optional<Set> s = in(*b);
      if (!s) continue;
      Set o = transfer(*b, std::move(*s), false);
      auto it = out.find(b);
      if (it == out.end() || it->second != o) {
        out[b] = std::move(o);
        changed = true;
      }
    }
  }
  for (const CFGBlock* b : *order)
    if (std::optional<Set> s = in(*b)) transfer(*b, std::move(*s), true);
  if (std::optional<Set> exit = in(cfg->getExit()))
    for (const auto& [v, t] : targets)
      if (!has(*exit, v)) res.unwrittenAtExit.insert(v);
  return res;
}

// STN-17, anroparen: lokala utan initierare (skalärer, och structar
// med trivial standardkonstruktor) som får sitt värde genom ett T&-argument.
struct LocalInit {
  std::set<const VarDecl*> structs;     // structar och arrayer som aldrig läses före en skrivning
  std::set<const VarDecl*> loopScalars;  // skalärer som en loop skriver före varje läsning
  std::map<const VarDecl*, std::string> why;  // struct eller array som läses före skrivning: var
  std::set<const Expr*> outArgs;        // T&-argumenten (DeclRefExpr) till egen kod
  std::vector<FunctionFacts::OutCall> conditions;
  // Undantaget (STN-17): skalärer som får sitt värde genom en lokal pekare eller en
  // lambda, med de `&x` och lambdor som då är tillåtna.
  std::set<const VarDecl*> aliasScalars;
  std::set<const UnaryOperator*> aliasAddresses;
  std::set<std::pair<const LambdaExpr*, const VarDecl*>> aliasCaptures;
  bool cfg = true;
};

LocalInit localInitialization(const FunctionDecl& fd, const LoanSummaries* lib) {
  LocalInit li;
  if (!fd.hasBody()) return li;
  std::map<const VarDecl*, InitTarget> targets;
  // STN-17 (memset över hela objektet): en lokal som en memset skriver helt
  // följs som en enda del också när dess fält inte är skalärer (en struct i
  // en struct, en array): bara en skrivning av hela objektet räknas.
  std::set<const VarDecl*> memsetTargets;
  std::function<void(const Stmt*)> memsets = [&](const Stmt* st) {
    if (st == nullptr || isa<LambdaExpr>(st)) return;
    if (const auto* c = dyn_cast<CallExpr>(st))
      if (auto m = wholeWrite(*c)) memsetTargets.insert(m->first);
    if (const auto* c = dyn_cast<CallExpr>(st))  // memcpy: källan ska ha ett värde
      if (auto m = memcpyWhole(*c); m && m->y != nullptr) memsetTargets.insert(m->y);
    for (const Stmt* k : st->children()) memsets(k);
  };
  memsets(fd.getBody());
  std::function<void(const Stmt*)> walk = [&](const Stmt* st) {
    if (st == nullptr || isa<LambdaExpr>(st)) return;
    if (const auto* ds = dyn_cast<DeclStmt>(st))
      for (const Decl* d : ds->decls())
        if (const auto* v = dyn_cast<VarDecl>(d);
            v != nullptr && v->hasLocalStorage() && !isa<ParmVarDecl, DecompositionDecl>(v) && v->getDeclContext() == &fd &&
            !v->getType()->isReferenceType()) {
          QualType t = v->getType();
          bool scalar = t->isIntegralOrEnumerationType() || t->isRealFloatingType();
          const auto* ce = v->getInit() != nullptr ? dyn_cast<CXXConstructExpr>(v->getInit()->IgnoreImplicit()) : nullptr;
          bool trivialStruct = ce != nullptr && ce->getConstructor()->isDefaultConstructor() &&
                               ce->getConstructor()->isTrivial() && !ce->requiresZeroInitialization();
          bool array = v->getType()->isConstantArrayType() && v->getInit() == nullptr;
          if ((scalar && v->getInit() == nullptr) || (!scalar && trivialStruct) || array) {
            if (auto parts = initParts(t)) targets[v] = {*parts, true};
            else if (memsetTargets.contains(v) && t.isTriviallyCopyableType(fd.getASTContext()))
              targets[v] = {{""}, true};
          }
        }
    for (const Stmt* k : st->children()) walk(k);
  };
  walk(fd.getBody());
  if (targets.empty()) return li;
  InitResult r = initialization(fd, targets, lib);
  li.cfg = r.cfg;
  for (const auto& [v, t] : targets) {
    bool scalar = v->getType()->isIntegralOrEnumerationType() || v->getType()->isRealFloatingType();
    if (!scalar && !r.violation.contains(v)) li.structs.insert(v);
    if (!scalar && r.violation.contains(v)) li.why[v] = r.violation.at(v);
    if (scalar && r.byLoop.contains(v) && !r.violation.contains(v)) li.loopScalars.insert(v);
    if (!scalar || r.violation.contains(v)) continue;
    if (auto it = r.viaPointer.find(v); it != r.viaPointer.end()) {
      li.aliasScalars.insert(v);
      li.aliasAddresses.insert(it->second.begin(), it->second.end());
    }
    if (auto it = r.viaLambda.find(v); it != r.viaLambda.end()) {
      li.aliasScalars.insert(v);
      for (const LambdaExpr* le : it->second) li.aliasCaptures.insert({le, v});
    }
  }
  for (const OutArg& a : r.outArgs) {
    li.outArgs.insert(a.ref);
    if (a.written) continue;
    const FunctionDecl* callee = a.call->getDirectCallee();
    li.conditions.push_back({usrOf(*callee), a.index,
                             "local variable '" + a.ref->getDecl()->getNameAsString() +
                                 "' without initializer is passed to '" + displayName(*callee) + "', which"});
  }
  return li;
}

}  // namespace

std::map<unsigned, std::string> parameterInitialization(const FunctionDecl& fd, const LoanSummaries* lib) {
  std::map<unsigned, std::string> out;
  if (!fd.hasBody() || fd.isTemplated()) return out;
  std::map<const VarDecl*, InitTarget> targets;
  std::map<const VarDecl*, unsigned> index;
  for (unsigned i = 0; i < fd.getNumParams(); ++i) {
    const ParmVarDecl* p = fd.getParamDecl(i);
    const auto* ref = p->getType()->getAs<LValueReferenceType>();
    if (ref == nullptr || ref->getPointeeType().isConstQualified()) continue;
    if (auto parts = initParts(ref->getPointeeType())) {
      targets[p] = {*parts, false};
      index[p] = i;
    }
  }
  if (targets.empty()) return out;
  InitResult r = initialization(fd, targets, lib);
  for (const auto& [v, i] : index) {
    std::string name = "'" + v->getNameAsString() + "'";
    if (!r.cfg) out[i] = "cannot be followed (no CFG)";
    else if (auto it = r.violation.find(v); it != r.violation.end()) out[i] = it->second;
    else if (r.unwrittenAtExit.contains(v)) out[i] = "may return without writing all of " + name;
    else out[i] = "";
  }
  return out;
}

namespace {

// Levande variabler efter varje uttryck i fd:s CFG. killAtAssign = false: en
// tilldelning `p = x` till en referens är en användning, ingen ny bindning,
// så bara deklarationen avslutar liveness. Observer får värdet efter satsen
// (analysen går baklänges och anropas före överföringen).
std::map<const Stmt*, std::set<const VarDecl*>> liveAfterStatements(const FunctionDecl& fd) {
  std::map<const Stmt*, std::set<const VarDecl*>> out;
  if (!fd.hasBody()) return out;
  AnalysisDeclContextManager mgr(fd.getASTContext());
  mgr.getCFGBuildOptions().setAllAlwaysAdd();
  // Konstruktorns initierare i CFG:n: `data(std::move(values))` (STN-57).
  mgr.getCFGBuildOptions().AddInitializers = true;
  AnalysisDeclContext* ac = mgr.getContext(&fd);
  if (ac == nullptr || ac->getCFG() == nullptr) return out;
  prepareCfg(*ac->getCFG());
  std::unique_ptr<LiveVariables> lv = LiveVariables::computeLiveness(*ac, false);
  if (lv == nullptr) return out;
  struct Collect : LiveVariables::Observer {
    std::map<const Stmt*, std::set<const VarDecl*>>& out;
    explicit Collect(std::map<const Stmt*, std::set<const VarDecl*>>& o) : out(o) {}
    void observeStmt(const Stmt* s, const CFGBlock*, const LiveVariables::LivenessValues& v) override {
      std::set<const VarDecl*>& live = out[s];  // ett uttryck kan förekomma flera gånger: unionen
      for (const VarDecl* d : v.liveDecls) live.insert(d);
      // STN-84: en levande bindning håller den dolda variabeln och sin
      // hållare levande; det är de som bär lånen (clang räknar bindningen).
      for (const BindingDecl* b : v.liveBindings) {
        if (const auto* dd = dyn_cast_or_null<VarDecl>(b->getDecomposedDecl())) live.insert(dd);
        if (const VarDecl* holding = b->getHoldingVar()) live.insert(holding);
      }
    }
  } collect(out);
  lv->runOnAllBlocks(collect);
  addHandlerLiveness(*ac->getCFG(), out, false);  // STN-175
  return out;
}

}  // namespace

bool isInterfaceContract(const FunctionDecl& fd) { return hasAnnotation(fd, "pork::interface_contract"); }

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

// STN-186: where the std::unique_ptr<T> of the program get their objects.
namespace {

const ClassTemplateSpecializationDecl* uniquePtrSpec(QualType t) {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  // STN-88: a std::shared_ptr<T> owns its object as well (its last owner
  // deletes it); its origins are T's, shared with std::unique_ptr<T>.
  if (spec == nullptr ||
      (spec->getQualifiedNameAsString() != "std::unique_ptr" && spec->getQualifiedNameAsString() != "std::shared_ptr") ||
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

std::vector<OwnedPointee> ownedPointees(QualType t, const ASTContext& ctx, const std::set<std::string>& owned) {
  std::vector<OwnedPointee> out;
  std::set<const CXXRecordDecl*> seen;
  pointeesIn(t, ctx, owned, true, out, seen);
  return out;
}

class OwnerOriginFinder : public RecursiveASTVisitor<OwnerOriginFinder> {
 public:
  OwnerOriginFinder(const ASTContext& ctx, TypeRules& types, FunctionFacts& f) : ctx_(ctx), types_(types), f_(f) {}
  bool shouldVisitTemplateInstantiations() const { return true; }
  bool shouldVisitImplicitCode() const { return true; }

  bool VisitCXXConstructExpr(CXXConstructExpr* e) {
    if (const auto* spec = uniquePtrSpec(e->getType()))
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
  bool VisitCallExpr(CallExpr* e) {
    QualType object;
    if (const auto* m = dyn_cast<CXXMemberCallExpr>(e); m != nullptr && m->getImplicitObjectArgument() != nullptr)
      object = m->getImplicitObjectArgument()->getType();
    if (const auto* o = dyn_cast<CXXOperatorCallExpr>(e); o != nullptr && o->getNumArgs() > 0 &&
                                                          isa_and_nonnull<CXXMethodDecl>(o->getDirectCallee()))
      object = o->getArg(0)->getType();
    stdCall(e->getDirectCallee(), object, {e->getArgs(), e->getNumArgs()});
    return true;
  }
  bool VisitCXXMemberCallExpr(CXXMemberCallExpr* e) {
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
  bool VisitCXXOperatorCallExpr(CXXOperatorCallExpr* e) {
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
  if (!callee->hasBody() || hasAnnotation(*callee, "pork::trusted")) return false;
  if (const auto* md = dyn_cast<CXXMethodDecl>(callee); md != nullptr && (md->isVirtual() || md->getParent()->isLambda()))
    return false;
  return !ctx.getSourceManager().isInSystemHeader(callee->getLocation());
}

// STN-186: the owners a function receives are those reachable from what
// it touches of its parameters and of *this, not from every type they reach.
// Each use of a parameter or of `this` is followed up through field accesses
// (`r.a.b`, `this->a`, `p->a`); the type reached there is touched, unless the
// value is only the object or an argument of a call judged on its own.
class TouchedOwners : public RecursiveASTVisitor<TouchedOwners> {
 public:
  TouchedOwners(const FunctionDecl& fd, const ASTContext& ctx, std::set<std::string>& out)
      : ctx_(ctx), pm_(const_cast<ASTContext&>(ctx).getParentMapContext()), out_(out) {
    for (const ParmVarDecl* p : fd.parameters()) params_.insert(p);
  }
  bool shouldVisitTemplateInstantiations() const { return true; }
  bool shouldVisitImplicitCode() const { return true; }

  bool VisitDeclRefExpr(DeclRefExpr* e) {
    if (const auto* p = dyn_cast<ParmVarDecl>(e->getDecl()); p != nullptr && params_.contains(p)) touch(e);
    return true;
  }
  bool VisitCXXThisExpr(CXXThisExpr* e) {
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
    if (const auto* md = dyn_cast<CXXMethodDecl>(&fd); md != nullptr && md->isInstance())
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

void classShape(const CXXMethodDecl& md, const TrustList& trust, FunctionFacts& f) {
  std::set<std::string> ignored;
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
  return isStdIteratorPointer(e->getType());
}

class IteratorOrigins : public RecursiveASTVisitor<IteratorOrigins> {
 public:
  IteratorOrigins(ASTContext& ctx, QualType ret) : ctx_(ctx), ret_(ret) {}
  Reason reason;
  bool shouldVisitImplicitCode() const { return true; }
  bool VisitVarDecl(VarDecl* v) {
    if (v->hasInit() && isStdIteratorPointer(v->getType()) && !isa<ParmVarDecl>(v)) check(v->getInit());
    return true;
  }
  bool VisitBinaryOperator(BinaryOperator* b) {
    if (b->getOpcode() == BO_Assign && isStdIteratorPointer(b->getLHS()->getType())) check(b->getRHS());
    return true;
  }
  // A cast to an iterator type that is used without a variable:
  // `*(static_cast<It>(&x) + 2)`.
  bool VisitExplicitCastExpr(ExplicitCastExpr* c) {
    if (isStdIteratorPointer(c->getType())) check(c);
    return true;
  }
  bool VisitReturnStmt(ReturnStmt* r) {
    if (r->getRetValue() != nullptr && isStdIteratorPointer(ret_)) check(r->getRetValue());
    return true;
  }
  bool VisitCallExpr(CallExpr* c) {
    const FunctionDecl* f = c->getDirectCallee();
    if (f == nullptr) return true;
    unsigned shift = isa<CXXOperatorCallExpr>(c) && isa<CXXMethodDecl>(f) ? 1 : 0;
    for (unsigned i = 0; i + shift < c->getNumArgs() && i < f->getNumParams(); ++i)
      if (isStdIteratorPointer(f->getParamDecl(i)->getType())) check(c->getArg(i + shift));
    return true;
  }
  bool VisitCXXConstructExpr(CXXConstructExpr* c) {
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
    struct Find : RecursiveASTVisitor<Find> {
      bool found = false;
      bool VisitVarDecl(VarDecl* v) {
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
  UserCodeScan scan(ctx.getSourceManager());
  // Kontraktsfunktionerna känns igen på annoteringen, som i resten av
  // LocalCheck (contractArgument), inte på namnrymden: egen kod i
  // namespace pork följs som all annan kod.
  auto contract = [](const FunctionDecl& f) { return isContractHelper(f); };
  auto runs = [&](const FunctionDecl* f) -> Reason {
    if (f == nullptr || f->isConsteval() || contract(*f) || conditionHint(*f)) return std::nullopt;
    // Redovisad själv: dess egen analys (transitivt i anropsgrafen) gäller.
    if (std::string u = usrOf(*f); callees.contains(u) || callees.contains(std::string(kDispatchPrefix) + u))
      return std::nullopt;
    for (const FunctionDecl* user : scan.from(*f)) {
      if (user->getCanonicalDecl() == fd.getCanonicalDecl()) continue;  // rekursion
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
  for (const CFGBlock* b : *cfg) {
    for (const CFGElement& el : *b) {
      Reason r;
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
static std::optional<std::string> pureCallOnSelf(const Stmt* s, const CXXRecordDecl& cls, const VarDecl* self,
                                                 SelfSeen& seen);
static std::optional<std::string> pureCallIn(const FunctionDecl* fn, const CXXRecordDecl& cls, const VarDecl* self,
                                             SelfSeen& seen) {
  if (fn == nullptr) return std::nullopt;
  const FunctionDecl* def = fn->getDefinition();
  // Kroppen i en annan TU (eller ingen): vad den gör med objektet syns inte.
  if (def == nullptr)
    return "passes the object under construction or destruction to '" + fn->getQualifiedNameAsString() +
           "', whose body is not in this translation unit";
  if (!seen.insert({def, self}).second) return std::nullopt;
  return pureCallOnSelf(def->getBody(), cls, self, seen);
}
static std::optional<std::string> pureCallOnSelf(const Stmt* s, const CXXRecordDecl& cls, const VarDecl* self,
                                                 SelfSeen& seen) {
  if (s == nullptr) return std::nullopt;
  if (const auto* call = dyn_cast<CallExpr>(s)) {
    const FunctionDecl* callee = call->getDirectCallee();
    const auto* md = dyn_cast_or_null<CXXMethodDecl>(callee);
    // Objektet och de uttryckliga argumenten (en operator som är metod har objektet först).
    const Expr* object = nullptr;
    unsigned first = 0;
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(call)) {
      object = mc->getImplicitObjectArgument();
    } else if (isa<CXXOperatorCallExpr>(call) && md != nullptr && md->isInstance() && call->getNumArgs() > 0) {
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
    if (dispatch && onSelf) {
      // Under konstruktionen når anropet den slutliga överskuggningen i C.
      const CXXMethodDecl* final = md->getCorrespondingMethodInClass(&cls);
      if (final == nullptr || final->isPureVirtual())
        return "calls pure virtual '" + md->getQualifiedNameAsString() +
               "' on the object under construction or destruction";
      target = final;
    } else if (dispatch && passesSelf()) {
      return "passes the object under construction or destruction to the dispatching call '" +
             md->getQualifiedNameAsString() + "'";
    } else if (dispatch) {
      target = nullptr;  // når inte objektet
    }
    if (target != nullptr) {
      if (onSelf)
        if (auto r = pureCallIn(target, cls, nullptr, seen)) return r;
      for (unsigned a = first; a < call->getNumArgs() && a - first < target->getNumParams(); ++a)
        if (isSelf(call->getArg(a), self))
          if (auto r = pureCallIn(target, cls, target->getParamDecl(a - first), seen)) return r;
    }
  }
  if (const auto* ce = dyn_cast<CXXConstructExpr>(s)) {
    const CXXConstructorDecl* ctor = ce->getConstructor();
    for (unsigned a = 0; ctor != nullptr && a < ce->getNumArgs() && a < ctor->getNumParams(); ++a)
      if (isSelf(ce->getArg(a), self))
        if (auto r = pureCallIn(ctor, cls, ctor->getParamDecl(a), seen)) return r;
  }
  for (const Stmt* c : s->children())
    if (auto r = pureCallOnSelf(c, cls, self, seen)) return r;
  return std::nullopt;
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
struct FieldUse : RecursiveASTVisitor<FieldUse> {
  const std::set<const FieldDecl*>& bad;
  bool touched = false;
  std::set<const CXXThisExpr*> asObject;
  std::vector<const CXXThisExpr*> uses;
  explicit FieldUse(const std::set<const FieldDecl*>& b) : bad(b) {}
  bool shouldVisitImplicitCode() const { return true; }
  bool shouldVisitTemplateInstantiations() const { return true; }
  bool isBad(const ValueDecl* d) const {
    const auto* f = dyn_cast_or_null<FieldDecl>(d);
    return f != nullptr && bad.contains(f);
  }
  bool VisitMemberExpr(MemberExpr* m) {
    if (isBad(m->getMemberDecl())) touched = true;
    if (const auto* t = dyn_cast<CXXThisExpr>(m->getBase()->IgnoreParenImpCasts())) asObject.insert(t);
    return true;
  }
  bool VisitDeclRefExpr(DeclRefExpr* d) {
    if (isBad(d->getDecl())) touched = true;  // &C::g
    return true;
  }
  bool VisitCXXThisExpr(CXXThisExpr* t) {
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
  if (!md.isInstance() || !md.hasBody() || isa<CXXConstructorDecl, CXXDestructorDecl>(md) ||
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

// STN-180 (condition 3): a trusted function with access to the private
// fields of `rd`: a member (also a member template), a friend function, or a
// function of a nested class or of a local class in a member function, at
// any depth, which reach them as members do. Any friend class counts. Pork
// does not see a trusted body, and Stone code could reach it.
bool hasTrustedAccess(const CXXRecordDecl& rd, const TrustList& trust) {
  struct Finder : RecursiveASTVisitor<Finder> {
    const TrustList& trust;
    const CXXRecordDecl& rd;
    bool found = false;
    Finder(const TrustList& t, const CXXRecordDecl& r) : trust(t), rd(r) {}
    bool shouldVisitTemplateInstantiations() const { return true; }
    bool shouldVisitImplicitCode() const { return true; }
    bool trusted(const FunctionDecl* fd) const {
      if (fd == nullptr) return false;
      for (const FunctionDecl* r : fd->redecls())
        if (hasAnnotation(*r, "pork::trusted")) return true;
      // The names the classification matches trust lines against: a member
      // of a class template is `lib::Table::get`, not `lib::Table<int>::get`.
      std::string alias = trustAlias(*fd);
      return trust.trustsFunction(fd->getQualifiedNameAsString()) || trust.trustsFunction(trustName(*fd)) ||
             (!alias.empty() && trust.trustsFunction(alias));
    }
    bool VisitFunctionDecl(FunctionDecl* fd) {
      found = found || trusted(fd);
      // A member defined outside the class: its body (local classes) too.
      if (const FunctionDecl* def = fd->getDefinition(); def != nullptr && def != fd && def->isOutOfLine())
        if (def->getBody() != nullptr) TraverseStmt(def->getBody());
      return !found;
    }
    bool VisitFriendDecl(FriendDecl* f) {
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
  struct Finder : RecursiveASTVisitor<Finder> {
    std::optional<std::string> out;
    bool shouldVisitImplicitCode() const { return true; }
    bool VisitCallExpr(CallExpr* c) {
      const FunctionDecl* f = c->getDirectCallee();
      if (out || f == nullptr || f->getASTContext().getSourceManager().isInSystemHeader(f->getLocation()))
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
    if (c->getASTContext().getSourceManager().isInSystemHeader(c->getLocation())) return name + " derives from std";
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
  struct Vars : RecursiveASTVisitor<Vars> {
    std::vector<const VarDecl*> vars;
    bool VisitVarDecl(VarDecl* v) {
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
      struct Refs : RecursiveASTVisitor<Refs> {
        const VarDecl* v;
        std::vector<const DeclRefExpr*> refs;
        explicit Refs(const VarDecl* v) : v(v) {}
        bool shouldVisitImplicitCode() const { return true; }
        bool shouldVisitLambdaBody() const { return true; }
        bool VisitDeclRefExpr(DeclRefExpr* d) {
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
    struct Refs : RecursiveASTVisitor<Refs> {
      const VarDecl* v;
      std::vector<const DeclRefExpr*> refs;
      explicit Refs(const VarDecl* v) : v(v) {}
      bool shouldVisitImplicitCode() const { return true; }
      bool shouldVisitLambdaBody() const { return true; }
      bool VisitDeclRefExpr(DeclRefExpr* d) {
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

Reason checkFunction(const FunctionDecl& fd, const TrustList& trust,
                     std::map<std::string, Callee>& callees,
                     std::set<std::string>& assumedTypes,
                     std::vector<DispatchCall>* dispatchCalls, const LoanSummaries* summaries,
                     bool* writesHidden, std::map<std::string, std::string>* readOnlyCalls,
                     std::vector<FunctionFacts::OutCall>* outCalls, std::vector<std::string>* all,
                     SelfUse selfUse, FunctionFacts* cStrings) {
  // Mönstret (beroende kod) klassas inte; instanserna klassas var för sig.
  if (fd.isTemplated()) return "template pattern (classified per instantiation)";
  if (isInterfaceContract(fd)) {
    std::string why;
    if (contractedMethod(fd, &why) == nullptr) return why;
    const auto* cs = dyn_cast_or_null<CompoundStmt>(fd.getBody());
    if (cs == nullptr) return std::string("an interface contract needs a body");
    for (const Stmt* s : cs->body())
      if (preCondition(s) == nullptr && postCondition(s) == nullptr)
        return std::string("an interface contract may only contain PORK_PRE and PORK_POST");
  }
  if (fd.isVariadic()) return "variadic function";
  if (const auto* md = dyn_cast<CXXMethodDecl>(&fd);
      md != nullptr && isa<CXXConstructorDecl, CXXDestructorDecl>(md) && md->getParent()->isPolymorphic()) {
    SelfSeen seen{{&fd, nullptr}};
    if (const auto* ctor = dyn_cast<CXXConstructorDecl>(md))
      for (const CXXCtorInitializer* init : ctor->inits())
        if (auto r = pureCallOnSelf(init->getInit(), *md->getParent(), nullptr, seen)) return r;
    if (auto r = pureCallOnSelf(fd.getBody(), *md->getParent(), nullptr, seen)) return r;
  }
  // STN-113: [[noreturn]] som når sitt slut; STN-114: en funktion med
  // returvärde som når slutet av kroppen utan return ([stmt.return]: odefinierat).
  if (fd.hasBody() && !fd.isMain() && !isInterfaceContract(fd) && !isa<CXXConstructorDecl, CXXDestructorDecl>(fd) &&
      (fd.isNoReturn() || !fd.getReturnType()->isVoidType())) {
    EndReach end = endReach(fd);
    if (fd.isNoReturn() && end.exit) return std::string("[[noreturn]] function may return");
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
        } else if (auto assumed = fieldsAssumptions(*bad, trust)) {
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
  bool refReturn = false, pointerReturn = false, thisReturn = false, memberRef = false;
  const ParmVarDecl* streamReturn = nullptr;
  QualType pointee = ret->getPointeeType();  // referens eller pekare
  if (!pointee.isNull() && (ret->isLValueReferenceType() || ret->isPointerType()) && pointee.isConstQualified()) {
    if (const auto* md = dyn_cast<CXXMethodDecl>(&fd); md != nullptr && md->isInstance() && !md->isConst()) {
      if (stop("return type " + types.typeName(ret) + " needs a const method")) return first;
    } else if (ret->isPointerType() && TypeRules::opaqueClass(pointee) && !pointee.isVolatileQualified()) {
      // STN-181: `const T*` to a class without a definition in the unit.
    } else if (auto w = types.whyNotValue(pointee.getUnqualifiedType())) {
      if (stop("return type " + types.typeName(ret) + *w)) return first;
    }
    (ret->isPointerType() ? pointerReturn : refReturn) = true;
  } else if (returnsThis(fd)) {
    thisReturn = true;  // STN-73: bara `return *this;`, se Checker
  } else if (userInserter(fd)) {
    streamReturn = fd.getParamDecl(0);  // STN-170, se Checker::streamReturnSource
  } else if (returnsMemberRef(fd)) {
    if (auto w = types.whyNotValue(pointee.getUnqualifiedType()))  // STN-76
      if (stop("return type " + types.typeName(ret) + *w)) return first;
    memberRef = true;
  } else if (!ret->isVoidType()) {
    if (auto w = types.whyNotValue(ret); w && !types.polymorphicValue(ret))
      if (stop("return type " + types.typeName(ret) + *w)) return first;
  }

  // STN-187: main(int argc, char** argv) with argc and argv used only in
  // `std::vector<std::string> args(argv, argv + argc);`.
  const VarDecl* argvCopy = nullptr;
  if (isMainWithArgv(fd)) {
    auto copy = argvCopyOf(fd);
    if (!copy) {
      if (stop(copy.error())) return first;
    } else {
      argvCopy = *copy;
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
  for (const ParmVarDecl* p : fd.parameters()) {
    if (argvCopy != nullptr) break;  // STN-187: both parameters are the command line
    if (isOutputStreamRef(p->getType())) continue;  // STN-170: en utström
    if (isInputStreamRef(p->getType())) continue;   // STN-171: en inström
    if (isIOStreamRef(p->getType())) continue;      // STN-171 del 3: båda hållen
    if (stop(types.paramReason(*p))) return first;
  }

  Checker checker(types, callees);
  std::vector<std::string> later;  // the checker's reasons after its first one
  if (all != nullptr) checker.collectAll(&later);
  checker.recordDispatchCalls(dispatchCalls);
  Checker::Effects effects;
  checker.recordEffects(&effects);
  if (refReturn) checker.allowRefReturn();
  if (pointerReturn) checker.allowPointerReturn();
  if (streamReturn != nullptr) checker.allowStreamReturn(streamReturn);
  if (thisReturn) checker.allowThisReturn();
  if (memberRef) checker.allowMemberRef();
  if (argvCopy != nullptr) checker.allowArgvCopy(argvCopy);
  checker.allowArrayPositions(arrayPositions(  // STN-191
      fd.getBody(), fd.getASTContext(),
      [&types](const FunctionDecl& f, unsigned i, unsigned j) { return types.libraryInterval(f, i, j); }));
  if (!roots.empty()) checker.allowRoots(std::move(roots));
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
    std::optional<std::set<const UnaryOperator*>> early = addressBeforeAssigned(fd);
    if (!early) {
      if (stop(std::string("cannot decide where locals without initializer are assigned"))) return first;
    } else {
      checker.allowUnassigned(fd, std::move(*maybe), std::move(*early));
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

}  // namespace pork
