#pragma once

#include "Facts.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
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

// Distinguish an implementation gap from a limit of the proof model.
inline constexpr char kUnhandledForm[] = "Silver does not handle ";
inline constexpr char kMixedChar[] = "mixed plain char signedness (SLV-2): ";
inline constexpr char kSeparateObjects[] = ": the model separates objects that may alias in the caller (SLV-201)";

inline bool unsupportedKind(std::string_view kind) {
  return kind == "not supported" || kind == "not supported yet" || kind == "outside Silver";
}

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
//  - "not supported yet": a form Silver cannot handle yet;
//  - "outside Silver": a restriction decided by a named Silver rule;
//  - "not supported": other missing support, such as a missing contract;
//  - "callee": the proof holds on the contract of another function, which
//    is not proved (relies on its postcondition, an interface, a comparator).
std::string notSilverKind(const std::string& reason);

// `s` as a JSON string, quotes included.
std::string jsonString(const std::string& s);

// The kinds in the order the summary counts them.
std::vector<std::string> notSilverKinds();

// SLV-188: what stopped Silver short of an answer, read from the reason of a
// verdict that is not silver with no answer, a model limit or a form that is
// not translated: where (phase), by what (tool), which limit with its value
// and unit, the option that moves it and the options to prove the function
// again past it. The text report and --verdicts-out show the same.
struct Limit {
  std::string phase;   // translation, proof, reachability, self-test, selection
  std::string tool;    // pork, or the prover
  std::string kind;    // time, memory, conflicts, iterations, elements,
                       // characters, bounds, not translated, tool error, not run
  std::uint64_t value = 0;
  std::string unit;    // s, MB, conflicts, iterations, elements, characters; "" without a value
  std::string option;  // the option that moves the limit, "" when none does
  std::string rerun;   // options that prove the function again past it, "" when none
};
// limitHit: the prover stopped at a limit of time, memory or conflicts
// (Verdict::limitHit); without it a prover that failed is a tool error.
// stop: where the prover stopped, as data (Verdict::stop); read when the
// reason starts with its text, else the reason's wording is read.
std::optional<Limit> limitOf(const std::string& reason, const std::string& function, const std::string& prover,
                             unsigned sizeBound, bool limitHit, const std::optional<ProverStop>& stop = std::nullopt);
// `proof (cbmc): time 10 s; rerun with --silver-function=f --silver-effort=thorough`
std::string limitText(const Limit& l);

// A reason with its names left out, for counting alike reasons together:
// every quoted name becomes '…' and the text ends before its first " (".
// "calls 'f<int>' with no definition in the analysed sources (trust it ...)"
// -> "calls '…' with no definition in the analysed sources".
std::string reasonShape(const std::string& text);

// The file: one line per function in `facts`, sorted by place and name.
std::string reasonsJson(const FactsMap& facts, const std::map<std::string, Verdict>& verdicts, const TrustList& trust,
                        const std::vector<std::string>& hiddenCode);

}  // namespace pork
