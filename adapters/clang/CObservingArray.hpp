#pragma once

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclCXX.h>

#include "LibraryOrigin.hpp"

namespace pork {

// STN-17, STN-260: a C++ aggregate that is a struct of C: no bases,
// nothing virtual, no default member initializers, reference fields or
// unnamed bit-fields, its default construction and its copies trivial (no
// user-provided constructor or assignment), not a lambda or a std type.
// Its fields are written, read and copied as in C.
inline bool cLikeAggregate(const clang::CXXRecordDecl& cxx) {
  if (cxx.isLambda() || cxx.isUnion() || !cxx.isAggregate() || cxx.getNumBases() != 0 || cxx.isPolymorphic() ||
      !cxx.hasTrivialDefaultConstructor() || !cxx.isTriviallyCopyable() || cxx.hasUserDeclaredCopyAssignment() ||
      cxx.hasUserDeclaredMoveAssignment() || cxx.field_empty() || library::systemDeclaration(cxx) ||
      library::inStdNamespace(cxx))
    return false;
  for (const clang::FieldDecl* f : cxx.fields())
    if (f->hasInClassInitializer() || f->getType()->isReferenceType() || f->isUnnamedBitField()) return false;
  return true;
}

// STN-260: a field `const T *p[N]` of a struct of C, or of a C++ aggregate
// that is one (cLikeAggregate), a fixed array of observing pointers. The
// type rules have checked each element as an observing pointer field; the
// loan model keeps all of them as one place, p[*].
inline bool cObservingArray(const clang::FieldDecl& f) {
  const clang::RecordDecl* rd = f.getParent();
  if (rd == nullptr || rd->isUnion() || library::systemDeclaration(*rd)) return false;
  if (const auto* cxx = llvm::dyn_cast<clang::CXXRecordDecl>(rd); cxx != nullptr && !cLikeAggregate(*cxx))
    return false;
  const auto* a = f.getASTContext().getAsConstantArrayType(f.getType());
  return a != nullptr && a->getSize() != 0 && a->getElementType()->isPointerType() &&
         a->getElementType()->getPointeeType().isConstQualified();
}

}  // namespace pork
