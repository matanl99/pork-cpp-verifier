#pragma once

#include "StackUsage.hpp"

namespace clang {
class ASTContext;
}

namespace pork {

// SLV-251: the unit's AST calls before inlining, for the stack bound
// (--stack-usage): every function with a body in the unit, also in
// system headers, lambdas and implicit special members, with its linker
// names and calls; the callees it only declares as nodes without a body.
StackGraph collectStackGraph(clang::ASTContext& ctx);

}  // namespace pork
