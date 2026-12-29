// Liveness for the loan model (LoanLiveness.cpp).
#pragma once

#include <clang/Analysis/AnalysisDeclContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/Stmt.h>

#include <map>
#include <set>

namespace pork::loancheck {

// The variables live after each statement of ac's function (a write
// through a reference is a use).
std::map<const clang::Stmt*, std::set<const clang::VarDecl*>> liveAfter(clang::AnalysisDeclContext& ac);

// `v = e` through the implicit or defaulted copy or move assignment of a
// standard library class, v a local of that class that is not a
// reference: the whole value of v is replaced (an iterator, a view). The
// variable assigned, or null.
const clang::VarDecl* wholeValueAssignment(const clang::Stmt* s);

}  // namespace pork::loancheck
