// STN-248: implicit compiler calls must retain their runtime semantics.
#pragma once
#include <clang/AST/Decl.h>
#include <clang/Basic/Builtins.h>

namespace pork {
inline bool reservedDefinition(const clang::FunctionDecl& fd) {
  const auto* id = fd.getIdentifier();
  if (!id) return false;
  const auto name = id->getName();
  static constexpr llvm::StringLiteral runtimeNames[] = {
      "__stack_chk_fail", "__gxx_personality_v0", "memcpy", "memmove", "memset", "memcmp"};
  static constexpr llvm::StringLiteral runtimePrefixes[] = {"__cxa_"};
  if (fd.isExternC()) {
    for (auto n : runtimeNames)
      if (name == n) return true;
    for (auto prefix : runtimePrefixes)
      if (name.starts_with(prefix)) return true;
    // A conflicting declaration can erase the builtin ID.
    if (fd.getBuiltinID() || clang::Builtin::Context::isBuiltinFunc(name)) return true;
  }
  return name.starts_with("__") ||
         (name.size() >= 2 && name[0] == '_' && name[1] >= 'A' && name[1] <= 'Z');
}
}  // namespace pork
