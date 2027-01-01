// STN-269: the vector types that are value types. Shared by the attribute
// check (STN-251), the type rules and the translation.
#pragma once

#include <clang/AST/ASTContext.h>
#include <clang/AST/Type.h>

#include <cstdint>
#include <optional>
#include <string>

namespace pork {

// The vector type t is, or null.
inline const clang::VectorType* vectorType(clang::QualType t) {
  if (t.isNull()) return nullptr;
  return t.getCanonicalType()->getAs<clang::VectorType>();
}

// Why the vector type v is not supported, or nothing: a vector of clang or
// GCC (`vector_size`, `ext_vector_type`) whose element is an integer type
// other than bool, float or double, whose lanes are a power of two, without
// padding, of 16, 32 or 64 bytes.
inline std::optional<std::string> vectorReason(const clang::VectorType& v, const clang::ASTContext& ctx) {
  using namespace clang;
  if (v.getVectorKind() != VectorKind::Generic) return std::string("a vector type of another target than x86-64, STN-269");
  QualType e = v.getElementType().getCanonicalType();
  const auto* b = dyn_cast<BuiltinType>(e.getTypePtr());
  if (b == nullptr || e.isVolatileQualified() || b->getKind() == BuiltinType::Bool ||
      !(b->isInteger() || b->getKind() == BuiltinType::Float || b->getKind() == BuiltinType::Double))
    return "a vector of " + e.getAsString() + ": lanes are integers other than bool, float or double, STN-269";
  unsigned lanes = v.getNumElements();
  if (lanes == 0 || (lanes & (lanes - 1)) != 0)
    return "a vector of " + std::to_string(lanes) + " lanes, not a power of two, STN-269";
  auto element = static_cast<std::uint64_t>(ctx.getTypeSizeInChars(e).getQuantity());
  auto size = static_cast<std::uint64_t>(ctx.getTypeSizeInChars(clang::QualType(&v, 0)).getQuantity());
  if (element * lanes != size) return std::string("a vector with padding, STN-269");
  if (size != 16 && size != 32 && size != 64)
    return "a vector of " + std::to_string(size) + " bytes, not 16, 32 or 64, STN-269";
  return std::nullopt;
}

}  // namespace pork
