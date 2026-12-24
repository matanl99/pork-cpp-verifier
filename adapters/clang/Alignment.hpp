// Object placement and alignment promises checked before ownership exemptions.
#pragma once
#include <clang/AST/Decl.h>
#include <optional>
#include <string>

namespace pork {
std::optional<std::string> alignmentProblem(const clang::FunctionDecl&);
}
