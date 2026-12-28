#pragma once

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclCXX.h>

#include "LibraryOrigin.hpp"

namespace pork {

// STN-260: a field `const T *p[N]` of a struct of C, a fixed array of
// observing pointers. The type rules have checked each element as an
// observing pointer field; the loan model keeps all of them as one place,
// p[*].
inline bool cObservingArray(const clang::FieldDecl& f) {
  const clang::RecordDecl* rd = f.getParent();
  if (rd == nullptr || llvm::isa<clang::CXXRecordDecl>(rd) || rd->isUnion() || library::systemDeclaration(*rd))
    return false;
  const auto* a = f.getASTContext().getAsConstantArrayType(f.getType());
  return a != nullptr && a->getSize() != 0 && a->getElementType()->isPointerType();
}

}  // namespace pork
