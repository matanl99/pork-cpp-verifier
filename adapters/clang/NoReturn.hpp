// STN-113 applies even when a later declaration adds the promise.
#pragma once
#include <clang/AST/Decl.h>

namespace pork {
bool mayReturnNormally(const clang::FunctionDecl& fd);
inline bool declaredNoReturn(const clang::FunctionDecl& fd) {
  for (const auto* d : fd.redecls())
    if (d->isNoReturn()) return true;
  return false;
}
}
