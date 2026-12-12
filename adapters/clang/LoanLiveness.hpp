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

}  // namespace pork::loancheck
