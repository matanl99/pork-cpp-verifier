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

// SLV-149: the kind of a not silver reason, the word in `not silver
// (model limit): ...`, one of kNotSilverKinds:
//  - "error": the prover found an execution with a run-time error or a
//    failed contract (a counterexample);
//  - "contradiction": the preconditions can never hold;
//  - "model limit": the proof reached a bound of the model (--vector-bound,
//    --vector-growth, --unwind) and found nothing else, or a line it never
//    reaches within those bounds;
//  - "no answer": the prover gave none within a limit (time, memory), or
//    the proof was not run here (--silver-function);
//  - "not supported": a form that is not translated to C, or a call with no
//    contract and no body;
//  - "callee": the proof holds on the contract of another function, which
//    is not proved (relies on its postcondition, an interface, a comparator).
std::string notSilverKind(const std::string& reason);

// `s` as a JSON string, quotes included.
std::string jsonString(const std::string& s);

// The kinds in the order the summary counts them.
std::vector<std::string> notSilverKinds();

// A reason with its names left out, for counting alike reasons together:
// every quoted name becomes '…' and the text ends before its first " (".
// "calls 'f<int>' with no definition in the analysed sources (trust it ...)"
// -> "calls '…' with no definition in the analysed sources".
std::string reasonShape(const std::string& text);

// The file: one line per function in `facts`, sorted by place and name.
std::string reasonsJson(const FactsMap& facts, const std::map<std::string, Verdict>& verdicts, const TrustList& trust,
                        const std::vector<std::string>& hiddenCode);

}  // namespace pork
