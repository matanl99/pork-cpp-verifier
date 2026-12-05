// STN-158: rena dataaggregat (delas av LocalCheck, LoanCheck och FlowBuild).
#pragma once

#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>

namespace pork {

// STN-158: ett rent dataaggregat: aggregat utan baser och utan egna
// medlemsfunktioner. Dess referensfält är lånefält; klasser med metoder och
// referensfält är kontextreferenser (STN-53).
inline bool plainAggregate(const clang::CXXRecordDecl& decl) {
  const clang::CXXRecordDecl* rd = decl.getDefinition();
  if (rd == nullptr || rd->isLambda() || !rd->isAggregate() || rd->getNumBases() != 0) return false;
  for (const clang::Decl* d : rd->decls())
    if (clang::isa<clang::FunctionTemplateDecl>(d) ||
        (clang::isa<clang::CXXMethodDecl>(d) && !d->isImplicit()))
      return false;
  return true;
}

// STN-14: en lokal klassdefinition (`int f() { struct Q { P p; int z; }; ... }`)
// som bara är data: ett rent dataaggregat (STN-158) som inte är en union, där
// varje medlem är ett fält utan standardinitierare (de implicita medlemmarna
// räknas inte). Deklarationen är då bara en typ; variablerna av typen granskas
// som andra lokaler (värdetyp, STN-14). Delas av LocalCheck och CTranslate.
inline bool localDataStruct(const clang::Decl& d) {
  const auto* rd = clang::dyn_cast<clang::CXXRecordDecl>(&d);
  if (rd == nullptr || !rd->isThisDeclarationADefinition() || rd->isUnion() || !plainAggregate(*rd)) return false;
  for (const clang::Decl* m : rd->decls()) {
    if (m->isImplicit()) continue;
    const auto* f = clang::dyn_cast<clang::FieldDecl>(m);
    if (f == nullptr || f->hasInClassInitializer()) return false;
  }
  return true;
}

}  // namespace pork
