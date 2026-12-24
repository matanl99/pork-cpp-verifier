#pragma once

#include "LibraryOrigin.hpp"

#include <clang/AST/DeclTemplate.h>

namespace pork::library {

// std::data(c) can run arbitrary c.data(). Share the same restriction
// across trust, loan summaries and position tracking.
inline bool arrayData(const clang::FunctionDecl& f) {
  using namespace clang;
  if (!f.getIdentifier() || f.getName() != "data" || !inStdNamespace(f) || !systemDeclaration(f) ||
      f.getTemplateSpecializationKind() != TSK_ImplicitInstantiation || f.getNumParams() != 1 ||
      !f.getReturnType()->isPointerType() || !f.getParamDecl(0)->getType()->isLValueReferenceType())
    return false;
  QualType t = f.getParamDecl(0)->getType().getNonReferenceType();
  if (f.getASTContext().getAsConstantArrayType(t)) return true;
  const auto* a = llvm::dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
  return a && a->getSpecializationKind() == TSK_ImplicitInstantiation && systemDeclaration(*a) &&
         a->getSpecializedTemplate()->getQualifiedNameAsString() == "std::array";
}

}  // namespace pork::library
