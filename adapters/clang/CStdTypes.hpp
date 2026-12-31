// Silver: recognising std types and paths in the C translation
// (CStdTypes.cpp): which std class template a type is, its arguments, and
// whether an expression is a stable path.
#pragma once

#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/Type.h>
#include <llvm/ADT/StringRef.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace pork::ctranslate {

using namespace clang;

const Expr* strip(const Expr* e);
const ClassTemplateSpecializationDecl* optionalSpec(const CXXRecordDecl* rd);
const ClassTemplateSpecializationDecl* optionalSpec(QualType t);
const ClassTemplateSpecializationDecl* namedSpec(const CXXRecordDecl* rd, llvm::StringRef name);
const ClassTemplateSpecializationDecl* expectedSpec(QualType t);
const ClassTemplateSpecializationDecl* unexpectedSpec(QualType t);
const ClassTemplateSpecializationDecl* uniqueSpec(QualType t);
const ClassTemplateSpecializationDecl* indirectSpec(QualType t);
const ClassTemplateSpecializationDecl* tupleSpec(const CXXRecordDecl* rd);
const ClassTemplateSpecializationDecl* tupleSpec(QualType t);
std::vector<QualType> tupleElements(const ClassTemplateSpecializationDecl& spec);
std::string tupleField(const ClassTemplateSpecializationDecl& spec, std::size_t i);
const ClassTemplateSpecializationDecl* vectorSpec(const CXXRecordDecl* rd);
const ClassTemplateSpecializationDecl* vectorSpec(QualType t);
const ClassTemplateSpecializationDecl* stdArraySpec(QualType t);
const ClassTemplateSpecializationDecl* bitsetSpec(QualType t);
const ClassTemplateSpecializationDecl* valarraySpec(QualType t);
const ClassTemplateSpecializationDecl* initListSpec(QualType t);
const ClassTemplateSpecializationDecl* stringSpec(const CXXRecordDecl* rd);
const ClassTemplateSpecializationDecl* stringSpec(QualType t);
const ClassTemplateSpecializationDecl* viewSpec(QualType t);
const CXXRecordDecl* pathDecl(QualType t);
bool anyType(QualType t);
const ClassTemplateSpecializationDecl* complexSpec(QualType t);
bool errorCodeType(QualType t);
const ClassTemplateSpecializationDecl* dequeSpec(const CXXRecordDecl* rd);
const ClassTemplateSpecializationDecl* dequeSpec(QualType t);
const ClassTemplateSpecializationDecl* listSpec(const CXXRecordDecl* rd);
bool forwardList(QualType t);
const ClassTemplateSpecializationDecl* listSpec(QualType t);
const ClassTemplateSpecializationDecl* inplaceVectorSpec(const CXXRecordDecl* rd);
const ClassTemplateSpecializationDecl* inplaceVectorSpec(QualType t);
std::optional<std::uint64_t> inplaceCapacity(const ClassTemplateSpecializationDecl& spec);
const ClassTemplateSpecializationDecl* sequenceSpec(const CXXRecordDecl* rd);
const ClassTemplateSpecializationDecl* sequenceSpec(QualType t);
const ClassTemplateSpecializationDecl* assocSpec(QualType t);
bool assocFlat(const ClassTemplateSpecializationDecl& spec);
// SLV-186: libstdc++ declares the members of the flat containers in a base
// (_Flat_map_impl, _Flat_set_impl); for one of them the container is the
// object's type.
bool flatImplMember(const CXXMethodDecl& md);
bool assocOrdered(const ClassTemplateSpecializationDecl& spec);
bool assocMulti(const ClassTemplateSpecializationDecl& spec);
bool assocIsMap(const ClassTemplateSpecializationDecl& spec);
bool assocIterType(QualType t);
// std::reverse_iterator<It> over an iterator of iterSpec (SLV-181).
bool reverseIterType(QualType t);
const ClassTemplateSpecializationDecl* iterSpec(QualType t);
const Expr* withoutBaseCasts(const Expr* e);
bool stablePath(const Expr* e);
const ClassTemplateSpecializationDecl* priorityQueueSpec(const CXXRecordDecl* rd);
const ClassTemplateSpecializationDecl* adaptorSpec(QualType t);
QualType adaptedContainer(QualType t);
std::string sequenceName(const ClassTemplateSpecializationDecl& spec);
const ClassTemplateSpecializationDecl* variantSpec(const CXXRecordDecl* rd);
const ClassTemplateSpecializationDecl* variantSpec(QualType t);
std::string memberName(const CXXMethodDecl& md);
QualType optionalValue(const ClassTemplateSpecializationDecl& spec);
bool isOrdering(QualType t);
bool isLiteralZero(QualType t);
bool isNullopt(QualType t);
bool thisPointerField(const Expr* e);
// arrayElements: also an element of a std::array reached through
// operator[], at, front or back. Only for a caller that evaluates the path
// once: a path may be read again after a write that changes its index.
bool isPath(const Expr* e, bool arrayElements = false);

}  // namespace pork::ctranslate
