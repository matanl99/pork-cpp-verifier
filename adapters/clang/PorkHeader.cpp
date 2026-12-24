#include "PorkHeader.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/Stmt.h>

#include <functional>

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
    case Annotation::provedFor: return "pork::proved_for";
    case Annotation::proofValue: return "pork::proof_value";
    case Annotation::post: return "pork::post";
    case Annotation::unchanged: return "pork::unchanged";
    case Annotation::old: return "pork::old";
    case Annotation::depends: return "pork::depends";
    case Annotation::dependsResult: return "pork::depends_result";
    case Annotation::loopInvariant: return "pork::loop_invariant";
    case Annotation::trusted: return "pork::trusted";
    case Annotation::stone: return "pork::stone";
    case Annotation::invariant: return "pork::invariant";
    case Annotation::interfaceContract: return "pork::interface_contract";
    case Annotation::equivalent: return "pork::equivalent";
    case Annotation::queue: return "pork::queue";
    case Annotation::effect: return "pork::effect";
  }
  return {};
}
}  // namespace

bool contractMarker(Annotation annotation) {
  switch (annotation) {
    case Annotation::pre:
    case Annotation::provedFor:
    case Annotation::proofValue:
    case Annotation::post:
    case Annotation::unchanged:
    case Annotation::old:
    case Annotation::depends:
    case Annotation::dependsResult:
    case Annotation::loopInvariant:
      return true;
    default:
      return false;
  }
}

bool isAnnotation(const clang::AnnotateAttr& a, Annotation annotation) {
  return std::string_view(a.getAnnotation()) == text(annotation);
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
