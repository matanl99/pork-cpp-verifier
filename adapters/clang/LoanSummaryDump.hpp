#pragma once
// --dump-loan-summary: the loan summary of a function as text, for people
// (debugging, review). Not the format between units (LoanSummaryText.cpp):
// that one leaves out absolute writes, and this shows them.
#include "LoanModel.hpp"

#include <clang/AST/Decl.h>

#include <optional>
#include <string>
#include <string_view>

namespace pork::loancheck {

// Does `filter` name fd: its name or qualified name, or for the call
// operator of a lambda, the function the lambda is written in.
bool dumpWanted(const clang::FunctionDecl& fd, std::string_view filter);

// The summary as text, a heading line and one line per entry. `summary`
// empty: no summary (the model rejected the body, or the function has
// none); `verdict` the loan model's verdict for the body.
std::string dumpSummary(const clang::FunctionDecl& fd, const std::optional<Summary>& summary,
                        const std::optional<std::string>& verdict);

}  // namespace pork::loancheck
