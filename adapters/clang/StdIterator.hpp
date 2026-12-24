#pragma once

// En pekare som är en std-behållares egen iterator (std::array<T, N>::iterator
// är `T*`). Delas av LocalCheck och LoanCheck: `++it`, `it + n` på en sådan
// pekare är iteratoroperationer som för std::vector, där de är anrop på en
// iteratorklass. Att positionen finns är en intervallfråga för Silver. Andra
// pekare (parametrar, `&x`, data()) har kvar regeln om pekararitmetik.
//
// Bara typnamnet avgör: clang behåller typedef-namnet `iterator` från
// begin()/end() i deklarationer och uttryck (`auto it = v.begin()`).

#include "LibraryOrigin.hpp"
#include <clang/AST/Decl.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/Type.h>
#include <clang/Basic/SourceManager.h>

namespace pork {

inline bool isStdIteratorPointer(clang::QualType t) {
  using namespace clang;
  if (t.isNull() || !t->isPointerType()) return false;
  for (QualType q = t;;) {
    const auto* td = q->getAs<TypedefType>();
    if (td == nullptr) return false;
    const TypedefNameDecl* d = td->getDecl();
    std::string name = d->getNameAsString();
    if ((name == "iterator" || name == "const_iterator") && isa<CXXRecordDecl>(d->getDeclContext()) &&
        d->getASTContext().getSourceManager().isInSystemHeader(d->getLocation()) &&
        library::inStdNamespace(*cast<CXXRecordDecl>(d->getDeclContext())))
      return true;
    QualType next = td->desugar();
    if (next == q) return false;
    q = next;
  }
}

}  // namespace pork
