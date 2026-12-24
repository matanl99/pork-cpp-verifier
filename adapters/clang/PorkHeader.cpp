#include "PorkHeader.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Stmt.h>

#include <algorithm>
#include <functional>
#include <array>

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

bool contractMarker(std::string_view annotation) {
  static constexpr std::array<std::string_view, 9> kMarkers = {
      "pork::pre", "pork::proved_for", "pork::proof_value", "pork::post", "pork::unchanged",
      "pork::old", "pork::depends", "pork::depends_result", "pork::loop_invariant"};
  return std::ranges::find(kMarkers, annotation) != kMarkers.end();
}

bool hasAnnotation(const clang::FunctionDecl& fd, std::string_view annotation) {
  // STN-256: a contract function's annotation counts only in pork's header.
  bool marker = contractMarker(annotation);
  const clang::SourceManager& sm = fd.getASTContext().getSourceManager();
  auto annotated = [&](const clang::FunctionDecl& d) {
    for (const clang::FunctionDecl* r : d.redecls())
      for (const auto* a : r->specific_attrs<clang::AnnotateAttr>())
        if (std::string_view(a->getAnnotation()) == annotation && (!marker || porkContractFunction(fd, *r, *a, sm)))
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

}  // namespace pork
