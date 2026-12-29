#pragma once

#include <clang/AST/Expr.h>

#include <set>

namespace pork::localcheck {

// STN-14: add the direct integer field accesses only if every use of
// the private, zero-initialized time object is accounted for.
bool checkedTimeFields(const clang::VarDecl& v, std::set<const clang::MemberExpr*>& checked);

}  // namespace pork::localcheck
