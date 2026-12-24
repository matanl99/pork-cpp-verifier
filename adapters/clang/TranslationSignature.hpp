#pragma once

#include <clang/AST/DeclCXX.h>
#include <vector>

namespace pork::ctranslate {

// Source semantics, independent of the C argument spelling. A const T&
// may be passed by value but still participates in the alias check.
struct TranslationSignature {
  struct Parameter {
    const clang::ParmVarDecl* decl;
    unsigned index;
    clang::QualType source;
    bool nonNull;
    bool pointeePlace;
    bool writable;
    const clang::ParmVarDecl* length;
    clang::QualType variableArrayElement;

    bool countsForAlias(bool buffer) const {
      return source->isReferenceType() || (pointeePlace && !buffer);
    }
    clang::QualType observed() const {
      return pointeePlace ? source->getPointeeType() : source.getNonReferenceType();
    }
  };

  const clang::CXXMethodDecl* receiver = nullptr;
  clang::QualType receiverType;
  bool receiverWritable = false;
  std::vector<Parameter> parameters;
  clang::QualType result;
  bool singleIntegerResultInput = false;
  bool bufferCandidate = false;
};

}  // namespace pork::ctranslate
