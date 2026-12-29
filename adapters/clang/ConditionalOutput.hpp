#pragma once

#include "StdOutput.hpp"

namespace pork {

// STN-170: only insertion chains on streams outside the program's data.
// The caller checks that the result of the conditional is discarded.
inline bool conditionalOutput(const clang::ConditionalOperator& choice) {
  auto output = [](const clang::Expr* arm) {
    const auto* step = insertionStep(arm->IgnoreParens());
    if (step == nullptr) return false;
    const clang::Expr* root = step->getArg(0);
    while (const auto* next = insertionStep(root->IgnoreParenImpCasts())) root = next->getArg(0);
    return !standardStream(root).empty() || !streamParameter(root).empty();
  };
  return choice.isGLValue() && output(choice.getTrueExpr()) && output(choice.getFalseExpr());
}

}  // namespace pork
