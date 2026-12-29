#pragma once

#include <clang/AST/Decl.h>

namespace pork::localcheck {

// STN-71: an automatic constexpr result with only static_assert reads.
bool staticExtrema(const clang::VarDecl& result);

}  // namespace pork::localcheck
