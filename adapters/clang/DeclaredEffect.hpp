// STN-258: what a trusted function of the program says about itself with
// PORK_EFFECT(word), in the words of summaries/std.txt. The loan model uses
// it as the function's summary, the same form a receipt gives a caller
// (an imported summary), and every caller's verdict shows it.
#pragma once

#include <clang/AST/Decl.h>

#include <expected>
#include <optional>
#include <string>

namespace pork {

enum class DeclaredEffect {
  reads,  // reads its arguments (and *this), writes nothing, keeps no loan
  self,   // as reads, and changes *this, not through what it holds
};

// nullopt: no PORK_EFFECT on the function. An error: the mark does not hold
// (the reason, for the analysis error at the mark).
std::optional<std::expected<DeclaredEffect, std::string>> declaredEffect(const clang::FunctionDecl& fd);

// What the callers' verdicts say: "reads its arguments, keeps no loan".
std::string effectText(DeclaredEffect e);

}  // namespace pork
