#pragma once

#include "StackUsage.hpp"

namespace clang {
class ASTContext;
}

namespace pork {

// SLV-251: the unit's calls at the level of emitted code, for the stack
// bound (--stack-usage): every function with a body in the unit, also in
// system headers, lambdas and implicit special members, with its linker
// names and calls; the callees it only declares as nodes without a body.
StackGraph collectStackGraph(clang::ASTContext& ctx);

}  // namespace pork
