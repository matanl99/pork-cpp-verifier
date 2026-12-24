#pragma once

#include <clang/AST/ASTContext.h>
#include <clang/AST/DeclCXX.h>
#include <clang/Basic/SourceManager.h>

namespace pork::library {

// Keep the questions separate. A program specialization in std can be a
// library call for flow and still have a body whose exceptions we inspect.
inline bool inStdNamespace(const clang::Decl& d) {
  return d.isInStdNamespace();
}

inline bool systemDeclaration(const clang::Decl& d) {
  return d.getASTContext().getSourceManager().isInSystemHeader(d.getLocation());
}

inline bool loanNamespace(const clang::Decl& d) {
  using namespace clang;
  for (const DeclContext* dc = d.getDeclContext(); dc; dc = dc->getParent()) {
    // A linkage specification around a top-level namespace is transparent.
    const auto* ns = dyn_cast<NamespaceDecl>(dc);
    if (ns && ns->getParent()->getRedeclContext()->isTranslationUnit())
      return ns->getName() == "std" || ns->getName() == "__gnu_cxx";
  }
  return false;
}

inline bool usesLibraryLoanRules(const clang::FunctionDecl& f) {
  return loanNamespace(f) || systemDeclaration(f);
}

inline bool flowLibraryCall(const clang::FunctionDecl& f) {
  const auto* dc = f.getDeclContext();
  return inStdNamespace(f) || (dc->isRecord() && inStdNamespace(*llvm::cast<clang::Decl>(dc)));
}

inline bool checkConstructorThrows(const clang::CXXConstructorDecl& ctor) {
  return inStdNamespace(*ctor.getParent()) || systemDeclaration(ctor);
}

inline bool usesThrowTables(const clang::FunctionDecl& f) {
  const auto* method = llvm::dyn_cast<clang::CXXMethodDecl>(&f);
  return systemDeclaration(f) || (method && systemDeclaration(*method->getParent()));
}

// A member can have a definition in the program even if its class was
// declared in a system header. Inspect the definition, never its first decl.
inline const clang::FunctionDecl* programDefinition(const clang::FunctionDecl& f) {
  const auto* def = f.getDefinition();
  return def && !systemDeclaration(*def) ? def : nullptr;
}

}  // namespace pork::library
