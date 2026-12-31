#pragma once
#include <clang/AST/Decl.h>
#include <optional>
#include <string>

namespace pork {
// Every value of the built-in integer source type fits the integer target.
bool integerRangeFits(clang::ASTContext& ctx, clang::QualType from, clang::QualType to);

std::optional<std::string> strictConversionProblem(const clang::FunctionDecl&);
}
