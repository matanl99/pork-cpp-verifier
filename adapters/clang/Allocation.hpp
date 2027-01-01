#pragma once

// STN-270: what a function does that may allocate, and the calls whose
// answers count, in source order (AllocEvent, core/Allocation.hpp turns
// them into the answer over the whole run).

#include <clang/AST/Decl.h>

#include <vector>

#include "Facts.hpp"

namespace pork {

std::vector<AllocEvent> allocationEvents(const clang::FunctionDecl& fd, const TrustList& trust);

}  // namespace pork
