#pragma once

#include <clang/AST/Type.h>

namespace pork {

// A plain char: signed for most targets (Char_S), unsigned with
// -funsigned-char and on Arm (Char_U). Not signed char or unsigned char,
// which are other types.
inline bool isPlainChar(clang::QualType t) {
  return t->isSpecificBuiltinType(clang::BuiltinType::Char_S) ||
         t->isSpecificBuiltinType(clang::BuiltinType::Char_U);
}

}  // namespace pork
