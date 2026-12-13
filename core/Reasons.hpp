#pragma once

#include "Facts.hpp"

#include <map>
#include <string>
#include <vector>

namespace pork {

// --reasons-out (docs/reasons.md): every reason per function, one JSON object
// per line, for measuring what a change of a rule would give. It changes no
// verdict and nothing on stdout.

// What a reason text says, for grouping: `rule` (STN-n from the text, or "?"
// when the text names none), `kind` (a short stable key), and where the text
// says them, the field and class of a type reason and the macro of a
// preprocessor reason.
struct ReasonInfo {
  std::string rule;
  std::string kind;
  std::string field;       // the field of the method's own class ("field 'g' of C"), the first one named
  std::string cls;         // that class
  std::string innerField;  // the field deepest in the explanation (the one that is not a value type)
  std::string innerClass;
  std::string macro;       // "under a condition on X", "the compiler macro 'X'"
  std::string help;        // the help entry for the reason (helpFor), or empty
};
ReasonInfo describeReason(const std::string& text);

// The help entry (docs/help/HLP-*.md) that says what to write instead, for a
// reason text of a not-stone, not bronze or not silver verdict: "HLP-SPAN-1",
// or empty when no entry fits that text for certain. No entry rather than the
// wrong one: a text that more than one case can give has none.
std::string helpFor(const std::string& reason);

// Every id helpFor can give, in the order of its table.
std::vector<std::string> helpIds();

// A not-stone reason that only passes on a callee's ("calls non-stone 'f'",
// "dispatches to non-stone 'f'").
bool demotedByCallee(const std::string& reason);

// A reason with its names left out, for counting alike reasons together:
// every quoted name becomes '…' and the text ends before its first " (".
// "calls 'f<int>' with no definition in the analysed sources (trust it ...)"
// -> "calls '…' with no definition in the analysed sources".
std::string reasonShape(const std::string& text);

// The file: one line per function in `facts`, sorted by place and name.
std::string reasonsJson(const FactsMap& facts, const std::map<std::string, Verdict>& verdicts, const TrustList& trust,
                        const std::vector<std::string>& hiddenCode);

}  // namespace pork
