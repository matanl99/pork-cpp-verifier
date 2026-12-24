// STN-258: what a trusted function of the program says about itself with
// PORK_EFFECT(word), in the words of summaries/std.txt. The loan model uses
// it as the function's summary, the same form a receipt gives a caller
// (an imported summary), and every caller's verdict shows it.
#pragma once

#include "LoanSummaries.hpp"

#include <clang/AST/Decl.h>

#include <expected>
#include <optional>
#include <string>
#include <string_view>

namespace pork {

// A word of std.txt that a trusted function may declare, and what it says
// in the loan model's terms. Another word is one more row of the table in
// DeclaredEffect.cpp, if a summary can say it with these fields.
struct DeclaredEffect {
  LoanEffect effect;
  std::string_view text;  // what the callers' verdicts say
  bool needsObject;       // a method with *this only
  bool changesObject;     // writes *this itself (not through what it holds); owners in it may be left empty
  bool operator==(const DeclaredEffect& o) const { return effect == o.effect; }
};

// nullopt: no PORK_EFFECT on the function. An error: the mark does not hold
// (the reason, for the analysis error at the mark).
std::optional<std::expected<DeclaredEffect, std::string>> declaredEffect(const clang::FunctionDecl& fd);

// What the callers' verdicts say: "reads its arguments, keeps no loan".
inline std::string effectText(const DeclaredEffect& e) { return std::string(e.text); }

}  // namespace pork
