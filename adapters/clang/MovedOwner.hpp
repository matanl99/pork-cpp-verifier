#pragma once

#include <clang/AST/Type.h>
#include <string>

namespace pork {
class OwningFields;

namespace localcheck {
// The loan model tracks these owners after a move, so testing the
// owner itself is allowed even though its former contents are gone.
bool trackedMovedOwner(clang::QualType t, OwningFields& owners, std::string& problem);
}  // namespace localcheck
}  // namespace pork
