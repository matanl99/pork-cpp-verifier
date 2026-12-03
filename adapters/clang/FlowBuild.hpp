#pragma once

#include "Flow.hpp"

#include <clang/AST/Decl.h>

namespace pork {
class LoanSummaries;
}

namespace pork {

// Bronze steg 1 (docs/bronze.md): funktionens kropp som flödesgraf för
// kärnan (core/Flow.hpp). Det som inte går att översätta sunt (lambdor,
// skrivning genom pekare eller iteratorer, destruktorer med egen kod) ger en
// graf med `unsupported` satt: flödet räknas då inte ut.
// `lib`: summaries/std.txt (BRZ-8: std-anrop som ger objektet ett nytt värde).
FlowGraph buildFlowGraph(const clang::FunctionDecl& fd, const LoanSummaries* lib = nullptr);

}  // namespace pork
