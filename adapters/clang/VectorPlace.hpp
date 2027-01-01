// STN-273: the position in a buffer that a vector load or store takes.
#pragma once

#include <clang/AST/Decl.h>
#include <clang/AST/Expr.h>

#include <cstdint>
#include <expected>
#include <optional>
#include <string>

namespace pork {

// A position in a buffer b named directly (a local or a parameter, also a
// reference to one, or a field of one through `.`): `b.data() + k`,
// `b.data()` or `&b[k]` for a std::span, std::array or std::vector, and
// also `b + k` and `b` for an array; under one cast to the intrinsic's
// pointer type.
struct VectorPlace {
  const clang::Expr* buffer = nullptr;    // b
  const clang::Expr* offset = nullptr;    // k; nullptr for the first element
  const clang::Expr* position = nullptr;  // the position, below the casts
  clang::QualType element;                // the element type, unqualified
  bool sized = false;                     // a std::span or std::vector (data and size); else an array or std::array
  bool span = false;                      // a std::span
  std::uint64_t length = 0;               // an array's length
  bool constElements = false;
};

// The position of the pointer argument of a load or store, or why it is
// not one, to follow `the pointer argument of 'f' `.
std::expected<VectorPlace, std::string> vectorPlace(const clang::Expr* argument, const clang::ASTContext& ctx);

// STN-273: an element type of a buffer: an integer type other than bool,
// std::byte, float or double; not volatile.
bool vectorElement(clang::QualType t);

}  // namespace pork
