#include "PorkHeader.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/Stmt.h>

#include <functional>
#include <iterator>

namespace pork {
namespace {
#include "PorkAnnotationsText.inc"
}  // namespace

bool annotationHeaderName(llvm::StringRef path) {
  return path.ends_with("pork/annotations.hpp") || path.ends_with("pork/annotations.h");
}

bool annotationHeader(llvm::StringRef path, llvm::StringRef text) {
  if (path.ends_with("pork/annotations.hpp")) return std::string_view(text) == kPorkAnnotationsHpp;
  if (path.ends_with("pork/annotations.h")) return std::string_view(text) == kPorkAnnotationsH;
  return false;
}

namespace {

bool inPorkFile(clang::SourceLocation at, const clang::SourceManager& sm) {
  clang::FileID id = sm.getFileID(at);
  clang::OptionalFileEntryRef file = sm.getFileEntryRefForID(id);
  return file && annotationHeader(file->getName(), sm.getBufferData(id));
}

bool written(clang::SourceLocation at, const clang::SourceManager& sm, int depth) {
  if (at.isInvalid() || depth > 64) return false;
  if (at.isFileID()) return inPorkFile(at, sm);
  return written(sm.getImmediateSpellingLoc(at), sm, depth + 1) &&
         written(sm.getImmediateExpansionRange(at).getBegin(), sm, depth + 1);
}

// The declaration (its name, its extent and its parameters) and, for a
// definition, every statement of its body.
bool declarationByPork(const clang::FunctionDecl& d, const clang::SourceManager& sm) {
  for (clang::SourceLocation at : {d.getLocation(), d.getBeginLoc(), d.getEndLoc()})
    if (!writtenByPork(at, sm)) return false;
  for (const clang::ParmVarDecl* p : d.parameters())
    for (clang::SourceLocation at : {p->getBeginLoc(), p->getEndLoc()})
      if (at.isValid() && !writtenByPork(at, sm)) return false;
  bool ok = true;
  std::function<void(const clang::Stmt*)> walk = [&](const clang::Stmt* s) {
    if (s == nullptr || !ok) return;
    for (clang::SourceLocation at : {s->getBeginLoc(), s->getEndLoc()})
      if (at.isValid() && !writtenByPork(at, sm)) ok = false;
    for (const clang::Stmt* k : s->children()) walk(k);
  };
  if (d.doesThisDeclarationHaveABody()) walk(d.getBody());
  return ok;
}

}  // namespace

bool writtenByPork(clang::SourceLocation at, const clang::SourceManager& sm) { return written(at, sm, 0); }

bool porkContractFunction(const clang::FunctionDecl& fd, const clang::FunctionDecl& carrier, const clang::Attr& a,
                          const clang::SourceManager& sm) {
  if (!writtenByPork(a.getLocation(), sm) || !declarationByPork(carrier, sm)) return false;
  // The code a call runs: an explicit specialization is the project's own
  // function with its own body; an instance runs its pattern.
  const clang::FunctionDecl* code = &fd;
  if (fd.getTemplateSpecializationKind() != clang::TSK_ExplicitSpecialization)
    if (const clang::FunctionDecl* pattern = fd.getTemplateInstantiationPattern()) code = pattern;
  // Its definition; without one, the declaration itself. Another
  // declaration without the annotation (a project's forward declaration)
  // changes neither.
  const clang::FunctionDecl* def = code->getDefinition();
  return declarationByPork(def != nullptr ? *def : *code, sm);
}

namespace {
std::string_view text(Annotation a) {
  switch (a) {
    case Annotation::pre: return "pork::pre";
    case Annotation::throwsIf: return "pork::throws_if";
    case Annotation::provedFor: return "pork::proved_for";
    case Annotation::proofValue: return "pork::proof_value";
    case Annotation::post: return "pork::post";
    case Annotation::unchanged: return "pork::unchanged";
    case Annotation::old: return "pork::old";
    case Annotation::depends: return "pork::depends";
    case Annotation::dependsResult: return "pork::depends_result";
    case Annotation::loopInvariant: return "pork::loop_invariant";
    case Annotation::active: return "pork::active";
    case Annotation::trusted: return "pork::trusted";
    case Annotation::stone: return "pork::stone";
    case Annotation::invariant: return "pork::invariant";
    case Annotation::interfaceContract: return "pork::interface_contract";
    case Annotation::equivalent: return "pork::equivalent";
    case Annotation::queue: return "pork::queue";
    case Annotation::effect: return "pork::effect";
    case Annotation::noAlloc: return "pork::no_alloc";
  }
  return {};
}
}  // namespace

bool contractMarker(Annotation annotation) {
  switch (annotation) {
    case Annotation::pre:
    case Annotation::throwsIf:
    case Annotation::provedFor:
    case Annotation::proofValue:
    case Annotation::post:
    case Annotation::unchanged:
    case Annotation::old:
    case Annotation::depends:
    case Annotation::dependsResult:
    case Annotation::loopInvariant:
    case Annotation::active:
      return true;
    default:
      return false;
  }
}

bool isAnnotation(const clang::AnnotateAttr& a, Annotation annotation) {
  return std::string_view(a.getAnnotation()) == text(annotation);
}

bool hasAnnotation(const clang::Decl& d, Annotation annotation) {
  if (const auto* fd = llvm::dyn_cast<clang::FunctionDecl>(&d)) return hasAnnotation(*fd, annotation);
  for (const clang::Decl* r : d.redecls())
    for (const auto* a : r->specific_attrs<clang::AnnotateAttr>())
      if (isAnnotation(*a, annotation)) return true;
  return false;
}

namespace {
bool porkAnnotationText(llvm::StringRef text) { return text.starts_with("pork::"); }
}  // namespace

bool porkMark(const clang::Attr& a) {
  if (const auto* d = llvm::dyn_cast<clang::AnnotateAttr>(&a)) return porkAnnotationText(d->getAnnotation());
  if (const auto* t = llvm::dyn_cast<clang::AnnotateTypeAttr>(&a)) return porkAnnotationText(t->getAnnotation());
  return false;
}

namespace {

constexpr Annotation kAnnotations[] = {
    Annotation::pre,           Annotation::throwsIf, Annotation::provedFor, Annotation::proofValue, Annotation::post,
    Annotation::unchanged,     Annotation::old,       Annotation::depends,           Annotation::dependsResult,
    Annotation::loopInvariant, Annotation::active,    Annotation::trusted,   Annotation::stone,     Annotation::invariant,
    Annotation::interfaceContract, Annotation::equivalent, Annotation::queue,        Annotation::effect,
    Annotation::noAlloc};
static_assert(std::size(kAnnotations) == static_cast<std::size_t>(Annotation::noAlloc) + 1,
              "every Annotation in kAnnotations");

// The macro a mark is written with.
const char* macroName(Annotation a) {
  switch (a) {
    case Annotation::trusted: return "PORK_TRUSTED";
    case Annotation::stone: return "PORK_STONE";
    case Annotation::invariant: return "PORK_INVARIANT";
    case Annotation::interfaceContract: return "PORK_INTERFACE_CONTRACT";
    case Annotation::equivalent: return "PORK_EQUIVALENT";
    case Annotation::queue: return "PORK_QUEUE";
    case Annotation::effect: return "PORK_EFFECT";
    case Annotation::noAlloc: return "PORK_NO_ALLOC";
    default: return "a contract marker";
  }
}

// A lambda's call operator (also of a generic lambda): no rule reads a
// mark there, its body is analysed as part of the function that writes it.
bool lambdaOperator(const clang::Decl& d) {
  const clang::Decl* x = &d;
  if (const auto* t = llvm::dyn_cast<clang::FunctionTemplateDecl>(x)) x = t->getTemplatedDecl();
  const auto* md = llvm::dyn_cast<clang::CXXMethodDecl>(x);
  return md != nullptr && md->getParent() != nullptr && md->getParent()->isLambda();
}

std::string declKind(const clang::Decl& d) {
  using namespace clang;
  if (isa<ParmVarDecl>(d)) return "a parameter";
  if (isa<FieldDecl>(d)) return "a field";
  if (isa<VarDecl>(d)) return "a variable";
  if (lambdaOperator(d)) return "a lambda";
  if (isa<FunctionDecl>(d)) return "a function";
  if (const auto* r = dyn_cast<RecordDecl>(&d)) return r->isUnion() ? "a union" : "a class";
  if (isa<EnumDecl>(d)) return "an enumeration";
  if (isa<EnumConstantDecl>(d)) return "an enumerator";
  if (isa<TypedefNameDecl>(d)) return "a type alias";
  if (isa<NamespaceDecl>(d)) return "a namespace";
  return std::string("a declaration (") + d.getDeclKindName() + ")";
}

}  // namespace

std::optional<std::string> markWithoutEffect(const clang::Decl& d, const clang::AnnotateAttr& a) {
  using namespace clang;
  llvm::StringRef text = a.getAnnotation();
  if (!porkAnnotationText(text)) return std::nullopt;
  std::optional<Annotation> mark;
  for (Annotation k : kAnnotations)
    if (isAnnotation(a, k)) mark = k;
  if (!mark) return "'" + text.str() + "' is no pork mark";
  if (contractMarker(*mark)) return std::nullopt;  // STN-256
  // The kinds of declaration a rule reads the mark on.
  bool function = isa<FunctionDecl>(d) && !lambdaOperator(d);
  bool here = false;
  const char* where = "a function";
  switch (*mark) {
    case Annotation::trusted:
      here = function || isa<FieldDecl>(d);  // STN-257: a field too
      where = "a function or a field";
      break;
    case Annotation::stone:
    case Annotation::invariant:
    case Annotation::interfaceContract:
    case Annotation::equivalent:
    case Annotation::effect:
    case Annotation::noAlloc: here = function; break;
    case Annotation::queue:
      here = isa<CXXRecordDecl>(d) && !cast<CXXRecordDecl>(d).isUnion();
      where = "a class";
      break;
    default: break;
  }
  if (here) return std::nullopt;
  return std::string(macroName(*mark)) + " on " + declKind(d) + " has no effect: it marks " + where;
}

bool hasAnnotation(const clang::FunctionDecl& fd, Annotation annotation) {
  // STN-256: a contract function's annotation counts only in pork's header.
  bool marker = contractMarker(annotation);
  const clang::SourceManager& sm = fd.getASTContext().getSourceManager();
  auto annotated = [&](const clang::FunctionDecl& d) {
    for (const clang::FunctionDecl* r : d.redecls())
      for (const auto* a : r->specific_attrs<clang::AnnotateAttr>())
        if (isAnnotation(*a, annotation) && (!marker || porkContractFunction(fd, *r, *a, sm)))
          return true;
    return false;
  };
  if (annotated(fd)) return true;
  // An instance has the annotation of the template it comes from; an
  // explicit specialization is a declaration of its own.
  if (fd.getTemplateSpecializationKind() == clang::TSK_ExplicitSpecialization) return false;
  const clang::FunctionDecl* pattern = fd.getTemplateInstantiationPattern();
  if (pattern == nullptr && fd.getPrimaryTemplate() != nullptr) pattern = fd.getPrimaryTemplate()->getTemplatedDecl();
  return pattern != nullptr && annotated(*pattern);
}

std::vector<EffectMark> effectMarks(const clang::FunctionDecl& fd) {
  std::vector<EffectMark> out;
  const clang::FunctionDecl* code = &fd;
  if (fd.getTemplateSpecializationKind() != clang::TSK_ExplicitSpecialization)
    if (const clang::FunctionDecl* pattern = fd.getTemplateInstantiationPattern()) code = pattern;
  for (const clang::FunctionDecl* r : code->redecls())
    for (const auto* a : r->specific_attrs<clang::AnnotateAttr>()) {
      if (!isAnnotation(*a, Annotation::effect)) continue;
      std::string word;
      if (a->args_size() == 1)
        if (const auto* s = llvm::dyn_cast<clang::StringLiteral>((*a->args_begin())->IgnoreParenImpCasts()))
          word = s->getString().str();
      out.push_back({word, a->getLocation()});
    }
  return out;
}

}  // namespace pork
