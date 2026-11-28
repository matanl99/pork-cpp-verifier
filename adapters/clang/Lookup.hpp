#pragma once

#include <clang/AST/ASTContext.h>
#include <clang/AST/DeclBase.h>

#include <llvm/ADT/StringRef.h>

namespace pork {

// Deklarationerna med namnet `name` direkt i `dc`. Slår bara upp en befintlig
// identifierare: IdentifierTable::get skulle lägga in en ny i AST-kontexten.
// Finns identifieraren inte har inget det namnet.
inline clang::DeclContextLookupResult lookupName(const clang::DeclContext& dc, llvm::StringRef name) {
  const clang::IdentifierTable& ids = dc.getParentASTContext().Idents;
  auto it = ids.find(name);
  if (it == ids.end()) return {};
  return dc.lookup(clang::DeclarationName(it->getValue()));
}

}  // namespace pork
