#pragma once

#include <clang/AST/ASTContext.h>
#include <clang/AST/DeclBase.h>

#include <llvm/ADT/StringRef.h>

namespace pork {

// Deklarationerna med namnet `name` direkt i `dc`. Slår bara upp en befintlig
// identifierare: IdentifierTable::get skulle lägga in en ny i AST-kontexten.
// Finns identifieraren inte har inget det namnet.
//
// Pork ska inte allokera i clangs tabeller. Identifierartabellen använder
// llvm::BumpPtrAllocator, som finns i en header och kompileras in där den
// används. Byggd med AddressSanitizer märker den en ny sida som förbjuden och
// släpper varje bit den lämnar ut; byggd utan (som libclang-cpp och libLLVM)
// märker den ingenting. Startade porks kopia en ny sida, förblev de poster
// som clang sedan lade på sidan märkta förbjudna, och ASan rapporterade
// use-after-poison när clang jämförde namn med memcmp. Minnet var giltigt,
// bara märkt fel, och felet fanns bara i ASan-bygget.
inline clang::DeclContextLookupResult lookupName(const clang::DeclContext& dc, llvm::StringRef name) {
  const clang::IdentifierTable& ids = dc.getParentASTContext().Idents;
  auto it = ids.find(name);
  if (it == ids.end()) return {};
  return dc.lookup(clang::DeclarationName(it->getValue()));
}

}  // namespace pork
