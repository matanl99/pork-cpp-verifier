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

}  // namespace pork
