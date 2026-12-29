#pragma once

#include <clang/AST/Expr.h>

namespace pork::localcheck {

// STN-171. The immutable local string borrowed by a checked search
// or a subrange observation, including observations of result copies.
const clang::VarDecl* matchSource(const clang::FunctionDecl& fd, const clang::Expr* e);

}  // namespace pork::localcheck
