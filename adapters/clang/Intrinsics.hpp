// STN-269: the x86 intrinsics that are value operations, as data
// (summaries/intrinsics.txt, built into the binary).
#pragma once

#include <clang/AST/Expr.h>

#include <optional>
#include <string>
#include <string_view>

namespace pork {

// Whether name is on the list of value intrinsics.
bool valueIntrinsic(std::string_view name);

// For a call to an intrinsic of clang's x86 headers, or to an
// __builtin_ia32_ builtin: nothing when it is a value operation (a listed
// function, or the builtin of a listed macro's expansion), else the reason.
// Not an intrinsic: no answer at all (the outer optional is empty).
std::optional<std::optional<std::string>> intrinsicCall(const clang::CallExpr& c, const clang::ASTContext& ctx);

// The generated list (summaries/intrinsics.txt, one name per line).
std::string_view builtinIntrinsicsText();

// SLV-255: the model of an x86 builtin (summaries/x86_builtins.txt), with
// @NAME@, @R@ and @P0@... still in it, or nothing.
std::optional<std::string> builtinModel(std::string_view builtin);
std::string_view builtinModelsText();

}  // namespace pork
