#pragma once
#include <clang/AST/Decl.h>
#include <optional>
#include <string>

namespace pork {
std::optional<std::string> strictConversionProblem(const clang::FunctionDecl&);
}
