#pragma once

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclBase.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/ExprCXX.h>
#include <clang/Basic/SourceManager.h>

#include <llvm/ADT/StringRef.h>

namespace pork {

// Deklarationerna med namnet `name` direkt i `dc`. Slår bara upp en befintlig
// identifierare: IdentifierTable::get skulle lägga in en ny i AST-kontexten.
// Finns identifieraren inte har inget det namnet.
//
// Pork ska inte allokera i clangs tabeller: allokeraren (BumpPtrAllocator)
// kompileras in där den används, så porks kopia och bibliotekets kan märka
// samma minne olika i ett ASan-bygge.
inline clang::DeclContextLookupResult lookupName(const clang::DeclContext& dc, llvm::StringRef name) {
  const clang::IdentifierTable& ids = dc.getParentASTContext().Idents;
  auto it = ids.find(name);
  if (it == ids.end()) return {};
  return dc.lookup(clang::DeclarationName(it->getValue()));
}

// d is named `name`. A conversion function, an operator or a constructor has
// no simple identifier, and NamedDecl::getName() asserts on those.
inline bool hasName(const clang::NamedDecl* d, llvm::StringRef name) {
  return d != nullptr && d->getIdentifier() != nullptr && d->getName() == name;
}

// A member function whose object is an argument apart from its parameters:
// an implicit object (`*this`), or the explicit object parameter of a std
// function, whose rules (summaries/std.txt, the std accessors) name the
// object as they do for other members. The program's own explicit object
// member functions (`this const auto& self`) are free functions whose first
// parameter is the object (STN-7).
inline bool objectMember(const clang::CXXMethodDecl* md) {
  if (md == nullptr || md->isStatic()) return false;
  if (!md->isExplicitObjectMemberFunction()) return true;
  return md->getASTContext().getSourceManager().isInSystemHeader(md->getLocation());
}
inline bool objectMember(const clang::CXXMethodDecl& md) { return objectMember(&md); }

// A call of a member operator whose object is argument 0 before the
// parameters (an implicit object, or a static operator, STN-164). With an
// explicit object parameter of the program's own (`this const T& self`)
// argument 0 is parameter 0.
inline bool objectBeforeParameters(const clang::Expr* call, const clang::Decl* callee) {
  const auto* md = llvm::dyn_cast_or_null<clang::CXXMethodDecl>(callee);
  return llvm::isa_and_nonnull<clang::CXXOperatorCallExpr>(call) && md != nullptr &&
         (md->isStatic() || objectMember(md));
}
inline bool objectBeforeParameters(const clang::Expr& call, const clang::Decl* callee) {
  return objectBeforeParameters(&call, callee);
}
inline bool objectBeforeParameters(const clang::Expr* call, const clang::Decl& callee) {
  return objectBeforeParameters(call, &callee);
}
inline bool objectBeforeParameters(const clang::Expr& call, const clang::Decl& callee) {
  return objectBeforeParameters(&call, &callee);
}

}  // namespace pork
