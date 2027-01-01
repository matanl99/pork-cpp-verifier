#include "Reasons.hpp"

#include "Classify.hpp"
#include "Levels.hpp"
#include "ProofBudget.hpp"
#include "Ports.hpp"

#include <limits>
#include <algorithm>
#include <cctype>
#include <regex>
#include <limits>
#include <tuple>

namespace pork {

namespace {

// Ordered: the first pattern that matches the whole text gives the kind and
// the rule that the check enforces (spec/1_stone.txt). A rule id in the text
// wins over that; "?" where neither says one.
struct KindRule {
  const char* kind;
  const char* pattern;
  const char* rule;
};
const KindRule kKinds[] = {
    {"not-analysed", "^checks between functions not run", "?"},
    // The thread rules before the loans: a loan of a task is about the task.
    {"threads", "^threads are not supported|\\(threads are not supported|\\(STN-(169|190|192|20[4-9]|21[01]|26[56])\\b",
     "STN-169"},
    {"loans", "^loans: ", "STN-62"},
    {"preprocessor", "under a condition on|the compiler macro|another compiler may see", "STN-131"},
    {"odr", "one definition rule|defined differently in the translation units", "STN-94"},
    {"hidden-code", "hidden from the analysis with PORK_ANALYSIS", "STN-128"},
    {"error-category", "std::error_category", "STN-174"},
    {"no-definition", "with no definition in the analysed sources", "?"},
    {"field-type", "^member of non-object type", "STN-7"},
    {"parameter-type", "^parameter '[^']*' (has type|is)", "STN-12"},
    {"return-type", "^return type ", "STN-9"},
    {"local-type", "^local variable '[^']*' has type", "STN-14"},
    {"global", "static storage|thread storage|thread_local", "STN-22"},
    {"pointer-arithmetic", "pointer arithmetic|pointer ordering", "STN-39"},
    {"side-effect", "side effect inside expression", "STN-20"},
    {"expression-type", "^expression of type", "STN-18"},
    {"variadic", "variadic", "STN-5"},
    {"exception", "\\bthrow|\\btry\\b|\\bcatch\\b|exception", "?"},
    {"unsupported", "^unsupported ", "?"},
};

// Reason text -> help entry. Ordered: the first pattern found in the text
// gives the entry. Each pattern is a text only that case gives (the entry
// quotes it under "When you see it"); tests/check_help.py checks that each
// entry's quotes occur in a corpus expect line that names the entry.
struct HelpRule {
  const char* id;
  const char* pattern;
};
const HelpRule kHelp[] = {
    {"HLP-PRE-WRAP-1", ", which wraps around, the proof holds\\)"},
    {"HLP-POST-1", " in place of its contract the proof holds: its postcondition says too little\\)"},
    {"HLP-OPTIONAL-1", "^precondition of 'std::optional::(operator\\*|operator->)': has_value\\(\\)|"
                       "^std::optional::value throws std::bad_optional_access: !has_value\\(\\)"},
    {"HLP-UARRAY-1", "^precondition of 'std::unique_ptr<T\\[\\]>::operator\\[\\]': "},
    {"HLP-SPAN-1", "^unsupported expression: ArraySubscriptExpr on a pointer|^pointer arithmetic or ordering"},
    {"HLP-MEMCPY-1", "^mem(cpy|move) other than between whole objects"},
    {"HLP-GNU-ASSERT-1", "cannot follow the loans of StmtExpr, the GNU form of assert"},
    {"HLP-MUTABLE-1", "^mutable lambda \\(state between calls\\)|^mutable lambda converted to std::function"},
    {"HLP-VLA-1", "^local variable '[^']*' of type .* is a variable length array \\(a compiler extension, not C\\+\\+\\)"},
    {"HLP-GLOBAL-1", "^uses variable '[^']*' with static storage|^side effect inside expression: .*'[^']*' is not "
                     "a local variable"},
    {"HLP-EFFECT-1", "^side effect inside expression: "},
    {"HLP-CRTP-1", "^unsupported cast: BaseToDerived of \\*this|^casts \\*this to its derived class \\(every "},
    {"HLP-ALIAS-1", "^loans: operands .* may be the same object and one is changed"},
    {"HLP-PORT-1", "^loans: calls '[^']*'( on '[^']*')?, which reaches a polymorphic object and may change '[^']*' "
                   "while '[^']*' borrows it and is used later"},
    {"HLP-CTOR-1", "^passes the object under construction or destruction to "},
    {"HLP-REFFIELD-1", "\\(field '[^']*' of [^()]* has type [^()]*&( \\(.*\\))?\\)+$"},
    {"HLP-OWN-1", "^new-expression outside the initializer of an owning field|^calls 'operator (new|delete)(\\[\\])?' "
                  "with no definition in the analysed sources, which is not trusted: use std::make_unique"},
    {"HLP-DEPENDS-1", " depends on .*, which PORK_DEPENDS does not allow"},
    {"HLP-RELIES-1", "^relies on the unproven postcondition of '"},
    {"HLP-LOOPINV-1", "^loop invariant: the postcondition of '[^']*' keeps its precondition"},
    {"HLP-TIMEOUT-5", "^prover failed: .*; possible model cost from "},
    {"HLP-TIMEOUT-2", "^prover failed: .* as often as the inputs say"},
    {"HLP-TIMEOUT-4", "^prover failed: .*; possible proof cost from the floating-point "},
    {"HLP-TIMEOUT-3", "^prover failed: .* two values that the inputs choose"},
    {"HLP-TIMEOUT-1", "^prover failed: [a-z]+ timed out"},
    {"HLP-RECURSIVE-1", "^Silver does not handle recursive type .+ yet"},
    {"HLP-FILE-1", "^(local variable|parameter) '[^']*' has type (std::)?FILE \\*( \\(|$)|"
                   "^expression of type (std::)?FILE \\*( \\(|$)|field '[^']*' of [^ ]+ has type (std::)?FILE \\* \\("},
    {"HLP-STRSTREAM-1", "^(local variable|parameter) '[^']*' has type (const )?std::(i|o)?strstream( &)? "
                        "\\(std::(i|o)?strstream (is polymorphic|has virtual base classes)\\)$|"
                        "^expression of type (const )?std::(i|o)?strstream \\("},
    {"HLP-LOCALE-1", "^calls '(std::)?setlocale' with no definition in the analysed sources"},
    {"HLP-MBSTATE-1", "has type (const )?(std::)?mbstate_t( \\*| &)? \\(|"
                      "^expression of type (const )?(std::)?mbstate_t \\*"},
    {"HLP-STREAMBUF-1", "has base std::basic_(streambuf|stringbuf|filebuf|syncbuf|spanbuf)<|"
                        "^member of non-object type [^ ]+ \\([^ ]+ has base std::strstreambuf"},
    {"HLP-VOID-1", "^(parameter|local variable) '[^']*' has type (const )?void \\*$|"
                   "^expression of type (const )?void \\*( \\(|$)|^return type (const )?void \\*$"},
    {"HLP-VOLATILE-1", "^(local variable|parameter) '[^']*' has type (const )?volatile |"
                       "^expression of type (const )?volatile |"
                       "^volatile member function$"},
    {"HLP-FENV-1", "^calls '(std::)?fe(clearexcept|testexcept|raiseexcept|getexceptflag|setexceptflag|getround|"
                   "setround|getenv|setenv|holdexcept|updateenv)' with no definition in the analysed sources"},
    {"HLP-BINARY-1", "^calls '(read|readsome|get|seekg|tellg)' on input stream |^calls '(write|put)' on output stream "
                     "|^expression of type std::(istreambuf_iterator|istream_iterator)<|has type [^ ]+ \\(.*std::fpos<"},
};


std::string place(const FunctionFacts& f) {
  return f.file + ":" + std::to_string(f.line) + ":" + std::to_string(f.column);
}

std::string verdictWord(const Verdict& v) {
  switch (v.kind) {
    case Verdict::Kind::trusted: return std::string(levelWord(LevelName::trusted));
    case Verdict::Kind::notStone: return std::string(levelWord(LevelName::notStone));
    default: return std::string(levelWord(LevelName::stone));
  }
}

void add(std::vector<std::string>& list, const std::string& text) {
  if (std::ranges::find(list, text) == list.end()) list.push_back(text);
}

// The text for a function whose own checks rejected it: the checks between
// functions (classify) only run for functions without own reasons.
constexpr const char* kBetweenFunctions =
    "checks between functions not run: the function has reasons of its own (STN-17 out-parameters of calls, "
    "STN-55 aliasing in dispatching calls, STN-109 hidden writes, STN-89 kept owners)";

}  // namespace

std::string jsonString(const std::string& s) {
  std::string out = "\"";
  for (unsigned char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\t': out += "\\t"; break;
      case '\r': out += "\\r"; break;
      default:
        if (c < 0x20) {
          static const char* hex = "0123456789abcdef";
          out += "\\u00";
          out += hex[c >> 4];
          out += hex[c & 15];
        } else {
          out += static_cast<char>(c);
        }
    }
  }
  return out + "\"";
}

std::string notSilverKind(const std::string& reason) {
  std::string_view r(reason);
  // the reason of the proof that answered, after what it is about
  for (std::string_view prefix : {"does not satisfy the contract of '"})
    if (r.starts_with(prefix))
      if (std::size_t colon = r.find("': ", prefix.size()); colon != std::string_view::npos)
        return notSilverKind(std::string(r.substr(colon + 3)));
  if (r.starts_with("the comparator ") && !r.contains(" (its order is not proved)"))
    if (std::size_t colon = r.find("strict weak order: "); colon != std::string_view::npos)
      return notSilverKind(std::string(r.substr(colon + 19)));
  if (r.starts_with("prover failed") || r.starts_with("not proved in this run")) return "no answer";
  // SLV-256: the stack bound is over --stack-limit or unknown, or a
  // thread's is over the thread stack (SLV-257).
  if ((r.starts_with("stack bound ") && r.contains(" bytes exceeds --stack-limit ")) ||
      r.starts_with("no stack bound with --stack-limit ") ||
      (r.starts_with("thread at ") && (r.contains(": no stack bound for the thread: ") ||
                                       r.contains(" bytes exceeds the thread stack "))))
    return "stack limit";
  if (r.starts_with("preconditions can never hold")) return "contradiction";
  if (r.starts_with(kModelLimit) || r.starts_with("preconditions cannot hold within the model's bounds") ||
      r.contains(" is never reached in the proof") ||
      r.contains(" does not fit the model") || r.contains(" is larger than the model (") || modelFinding(r))
    return "model limit";
  // STN-228: a function of a receipt that is not silver there is a callee;
  // SLV-21 excludes a call whose receipt provides no contract for it.
  if (r.starts_with("calls '") && r.contains(" but not silver in the receipt of ")) return "callee";
  // SLV-171: an operation whose laws are not proved for all values gives a
  // result the standard leaves open, not a run-time error ([numerics.defns]).
  if (r.starts_with("the operation of '") && r.contains("' is not shown commutative and associative"))
    return "not supported";
  if (r.starts_with(kUnhandledForm)) return "not supported yet";
  if (r.starts_with(kMixedChar) || r.ends_with(kSeparateObjects) ||
      (r.starts_with("call to '") && r.contains("' (SLV-21): the receipt of ")))
    return "outside Silver";
  if (r.starts_with("cannot translate") || r.starts_with("no contract for '")) return "not supported";
  if (r.starts_with("relies on ") || r.starts_with("the interface contract '") || r.starts_with("the comparator "))
    return "callee";
  return "error";
}

namespace {

// The number right before ` <unit>` in r (`after 10 s`, `limit of 64
// steps`), 0 when there is none.
std::uint64_t numberBefore(std::string_view r, std::string_view unit) {
  for (std::size_t at = r.find(unit); at != std::string_view::npos; at = r.find(unit, at + 1)) {
    if (at < 2 || r[at - 1] != ' ' || !std::isdigit(static_cast<unsigned char>(r[at - 2]))) continue;
    if (at + unit.size() < r.size() && std::isalnum(static_cast<unsigned char>(r[at + unit.size()]))) continue;
    std::size_t from = at - 1;
    while (from > 0 && std::isdigit(static_cast<unsigned char>(r[from - 1]))) --from;
    std::uint64_t n = 0;
    for (std::size_t i = from; i < at - 1; ++i) n = n * 10 + static_cast<std::uint64_t>(r[i] - '0');
    return n;
  }
  return 0;
}

// The number that follows `before`, or 0.
std::uint64_t numberAfter(std::string_view r, std::string_view before) {
  std::size_t at = r.find(before);
  if (at == std::string_view::npos) return 0;
  std::uint64_t n = 0;
  for (std::size_t i = at + before.size(); i < r.size() && std::isdigit(static_cast<unsigned char>(r[i])); ++i)
    n = n * 10 + static_cast<std::uint64_t>(r[i] - '0');
  return n;
}

std::string quotedName(const std::string& function) {
  bool plain = std::ranges::all_of(function, [](char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == ':';
  });
  return plain ? function : "'" + function + "'";
}

}  // namespace

std::optional<Limit> limitOf(const std::string& reason, const std::string& function, const std::string& prover,
                             unsigned sizeBound, bool limitHit, const std::optional<ProverStop>& stop) {
  const std::string kind = notSilverKind(reason);
  if (kind != "no answer" && kind != "model limit" && !unsupportedKind(kind)) return std::nullopt;
  std::string_view r(reason);
  const std::string chosen = "--silver-function=" + quotedName(function);
  Limit l;
  l.tool = prover;
  auto withValue = [&](std::string k, std::string_view unit, std::string option, std::string rerun) {
    l.kind = std::move(k);
    l.value = numberBefore(r, unit);
    l.unit = l.value != 0 ? std::string(unit) : std::string();
    l.option = std::move(option);
    l.rerun = rerun.empty() ? std::string() : chosen + " " + rerun;
    return l;
  };
  // Diamond marks an unchecked domain before the equality comparison.
  // Choosing the function again cannot make its reference eligible.
  if (r.starts_with(kModelLimit) && r.substr(kModelLimit.size()).starts_with("PORK_EQUIVALENT: ")) {
    l.phase = "selection";
    l.tool = "pork";
    l.kind = "not run";
    return l;
  }
  if (r.starts_with("not proved in this run")) {
    l.phase = "selection";
    l.tool = "pork";
    l.kind = "not run";
    l.option = "--silver-function";
    l.rerun = chosen;
    return l;
  }
  if (kind == "no answer") {
    l.phase = r.starts_with("prover failed (reachability self-test):") ? "reachability" : "proof";
    constexpr std::string_view native = "prover failed: ESBMC C++ native: ";
    if (r.starts_with(native)) {
      r.remove_prefix(native.size());
      l.tool = "esbmc-cpp-native";
      l.kind = std::string(r.substr(0, r.find(':')));
      return l;
    }
    if (r.starts_with("prover failed: ESBMC C++: ")) {
      l.tool = "esbmc-cpp";
      if (r.contains("no observed return")) {
        l.kind = "missing return witness";
        return l;
      }
      if (r.contains("timed out after ") || r.contains("budget exhausted after ")) limitHit = true;
    } else if (stop && !stop->reason.empty() && r.starts_with(stop->reason)) {
      // The stop as the prover and the query gave it: no wording is read.
      l.phase = stop->phase;
      if (!stop->tool.empty()) l.tool = stop->tool;
      if (!stop->limit) {
        l.kind = "tool error";
        return l;
      }
      if (stop->budgetSeconds != 0) {
        l.tool = "pork";
        const std::uint64_t s = stop->budgetSeconds;
        l.kind = "time";
        l.value = s;
        l.unit = "s";
        l.option = "--silver-budget";
        l.rerun = chosen + " --silver-budget=" + std::to_string(2 * s);
        return l;
      }
      auto measured = [&](std::string k, std::uint64_t value, std::string unit, std::string option, std::string rerun) {
        l.kind = std::move(k);
        l.value = value;
        l.unit = std::move(unit);
        l.option = std::move(option);
        l.rerun = chosen + " " + rerun;
        return l;
      };
      if (stop->memoryMB != 0)
        return measured("memory", stop->memoryMB, "MB", "--silver-memory",
                        "--silver-memory=" + std::to_string(2ull * stop->memoryMB));
      if (stop->conflicts != 0)
        return measured("conflicts", stop->conflicts, "conflicts", "--silver-conflicts",
                        "--silver-conflicts=" + std::to_string(2ull * stop->conflicts));
      if (const std::uint64_t s = stop->timeoutSeconds; s != 0)
        return measured("time", s, "s", "--silver-timeout",
                        s < 120 ? "--silver-effort=thorough" : "--silver-timeout=" + std::to_string(2 * s));
      // A limit the stop does not measure: read the reason as before.
    }
    for (std::string_view t : {"esbmc", "cbmc", "eva"})
      if (r.contains(std::string(t) + " ")) {
        l.tool = std::string(t);
        break;
      }
    // Anything but a limit is a failure of the tool, not of the model: more
    // time or memory is not the advice.
    if (!limitHit) {
      l.kind = "tool error";
      return l;
    }
    if (auto at = r.find(ProofBudget::exhaustedText()); at != r.npos) {
      // A prior solver timeout in the same message has its own limit.
      r.remove_prefix(at);
      l.tool = "pork";
      const auto seconds = numberBefore(r, "s");
      return withValue("time", "s", "--silver-budget", "--silver-budget=" +
                       std::to_string(seconds > std::numeric_limits<unsigned>::max() / 2 ? 0 : 2 * seconds));
    }
    if (std::uint64_t mb = numberBefore(r, "MB"); r.contains("out of memory") && mb != 0)
      return withValue("memory", "MB", "--silver-memory", "--silver-memory=" + std::to_string(2 * mb));
    if (std::uint64_t n = numberBefore(r, "conflicts"); r.contains(" gave up after ") && n != 0)
      return withValue("conflicts", "conflicts", "--silver-conflicts", "--silver-conflicts=" + std::to_string(2 * n));
    if (std::uint64_t s = numberBefore(r, "s"); s != 0)
      return withValue("time", "s", "--silver-timeout",
                       s < 120 ? "--silver-effort=thorough" : "--silver-timeout=" + std::to_string(2 * s));
    // A limit the reason does not measure.
    l.kind = "time";
    l.option = "--silver-timeout";
    l.rerun = chosen + " --silver-effort=thorough";
    return l;
  }
  if (unsupportedKind(kind)) {
    l.phase = "translation";
    l.tool = "pork";
    l.kind = "not translated";
    return l;
  }
  // A model limit.
  if (r.contains(kLoopBoundFailure)) {
    l.phase = "proof";
    std::uint64_t n = numberBefore(r, "steps");
    if (r.contains("(raise --unwind or --max-array-unwind)"))
      return withValue("iterations", "steps", "--max-array-unwind", "");
    // The count is the model's size: twice it as the growth (or the bound)
    // goes past it whatever the other is.
    if (r.contains("a loop over a container; raise --vector-growth"))
      return withValue("iterations", "steps", "--vector-growth", "--vector-growth=" + std::to_string(2 * n));
    if (r.contains("a loop over a span; raise --vector-bound"))
      return withValue("iterations", "steps", "--vector-bound", "--vector-bound=" + std::to_string(2 * n));
    return withValue("iterations", "steps", "--unwind", "--unwind=" + std::to_string(2 * n));
  }
  if (r.contains(" may grow beyond ")) {
    l.phase = "proof";
    std::string_view unit = r.contains(" characters (raise") ? "characters" : "elements";
    return withValue(std::string(unit), unit, "--vector-growth",
                     "--vector-growth=" + std::to_string(2 * numberBefore(r, unit)));
  }
  if (std::size_t at = r.find("; raise --vector-bound to "); at != std::string_view::npos) {
    l.phase = "translation";
    l.tool = "pork";
    std::string to(r.substr(at + 26, r.find_first_not_of("0123456789", at + 26) - at - 26));
    return withValue("elements", "elements", "--vector-bound", to.empty() ? "" : "--vector-bound=" + to);
  }
  if (r.contains("above --vector-bound + --vector-growth")) {
    l.phase = "translation";
    l.tool = "pork";
    // The size is named as "N elements", "N characters," or, for a span
    // with the size in its type, "with extent N".
    std::string_view unit = r.contains(" characters, above ") ? "characters" : "elements";
    std::uint64_t n = numberBefore(r, unit == "characters" ? "characters," : unit);
    if (n == 0) n = numberAfter(r, " with extent ");
    l.kind = std::string(unit);
    l.value = n;
    l.unit = n != 0 ? std::string(unit) : std::string();
    // The option is an unsigned, and the model adds --vector-growth to it:
    // a size that half its range does not hold gets no advice.
    if (n != 0 && n <= std::numeric_limits<unsigned>::max() / 2) {
      l.option = "--vector-bound";
      l.rerun = chosen + " --vector-bound=" + std::to_string(n);
    }
    return l;
  }
  auto bounds = [&](std::string phase) {
    l.phase = std::move(phase);
    l.kind = "bounds";
    l.value = sizeBound;
    l.unit = sizeBound != 0 ? "elements" : "";
    l.option = sizeBound != 0 ? "--vector-bound" : "--unwind";
    l.rerun = sizeBound != 0 ? chosen + " --vector-bound=" + std::to_string(2 * sizeBound) : std::string();
    return l;
  };
  if (r.contains(" is never reached in the proof")) return bounds("reachability");
  if (r.starts_with("preconditions cannot hold within the model's bounds")) return bounds("self-test");
  // Another limit of the model: the option it names, if any.
  l.phase = "proof";
  l.kind = "bounds";
  if (std::size_t at = r.find("raise --"); at != std::string_view::npos) {
    std::size_t end = r.find_first_of(" ;),", at + 6);
    l.option = std::string(r.substr(at + 6, end == std::string_view::npos ? end : end - at - 6));
  }
  return l;
}

std::string limitText(const Limit& l) {
  std::string out = l.phase + " (" + l.tool + "): ";
  if (l.value == 0) out += l.kind;
  else if (l.kind == l.unit || (l.kind == "iterations" && l.unit == "steps"))
    out += std::to_string(l.value) + " " + l.unit;
  else out += l.kind + " " + std::to_string(l.value) + " " + l.unit;
  if (l.kind == "tool error") out += ", not a limit of the model";
  if (!l.rerun.empty()) out += "; rerun with " + l.rerun;
  else if (!l.option.empty()) out += "; raise " + l.option;
  return out;
}

std::vector<std::string> notSilverKinds() {
  return {"error", "contradiction", "model limit", "no answer",
          "not supported yet", "outside Silver", "not supported", "callee", "stack limit"};
}

bool demotedByCallee(const std::string& reason) {
  return reason.starts_with("calls non-stone '") || reason.starts_with("dispatches to non-stone '");
}

std::string reasonShape(const std::string& text) {
  std::string out;
  int depth = 0;  // inside a type's template arguments (`std::function<int (int)>`)
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '\'') {
      std::size_t end = text.find('\'', i + 1);
      if (end != std::string::npos) {
        out += "'\u2026'";
        i = end;
        continue;
      }
    }
    bool afterWord = i > 0 && text[i - 1] != ' ';
    if (text[i] == '<' && afterWord) ++depth;
    if (text[i] == '>' && depth > 0) --depth;
    if (depth == 0 && text.compare(i, 2, " (") == 0) break;
    out += text[i];
  }
  return out;
}

std::string helpFor(const std::string& reason) {
  static const std::vector<std::regex> patterns = [] {
    std::vector<std::regex> out;
    for (const HelpRule& h : kHelp) out.emplace_back(h.pattern);
    return out;
  }();
  for (std::size_t i = 0; i < std::size(kHelp); ++i)
    if (std::regex_search(reason, patterns[i])) return kHelp[i].id;
  return "";
}

std::vector<std::string> helpIds() {
  std::vector<std::string> out;
  for (const HelpRule& h : kHelp)
    if (std::ranges::find(out, h.id) == out.end()) out.emplace_back(h.id);
  return out;
}

ReasonInfo describeReason(const std::string& text) {
  static const std::vector<std::regex> patterns = [] {
    std::vector<std::regex> out;
    for (const KindRule& k : kKinds) out.emplace_back(k.pattern);
    return out;
  }();
  ReasonInfo info;
  for (std::size_t i = 0; i < std::size(kKinds); ++i)
    if (const KindRule& k = kKinds[i]; std::regex_search(text, patterns[i])) {
      info.kind = k.kind;
      info.rule = k.rule;
      break;
    }
  if (info.kind.empty()) {
    info.kind = "other";
    info.rule = "?";
  }
  static const std::regex id("\\b(STN|SLV|BRZ)-[0-9]+\\b");
  if (std::smatch m; info.kind != "not-analysed" && std::regex_search(text, m, id)) info.rule = m.str();
  static const std::regex field("field '([^']+)' of ([^ ()]+(?:<[^()]*>)?)");
  for (auto it = std::sregex_iterator(text.begin(), text.end(), field); it != std::sregex_iterator(); ++it) {
    if (info.field.empty()) {
      info.field = (*it)[1];
      info.cls = (*it)[2];
    }
    info.innerField = (*it)[1];
    info.innerClass = (*it)[2];
  }
  static const std::regex condition("under a condition on ([A-Za-z_][A-Za-z_0-9]*)");
  static const std::regex compilerMacro("the compiler macro '([A-Za-z_][A-Za-z_0-9]*)'");
  if (std::smatch m; std::regex_search(text, m, condition) || std::regex_search(text, m, compilerMacro))
    info.macro = m[1];
  info.help = helpFor(text);
  return info;
}

std::string reasonsJson(const FactsMap& facts, const std::map<std::string, Verdict>& verdicts, const TrustList& trust,
                        const std::vector<std::string>& hiddenCode) {
  std::map<std::string, std::vector<CalleeProblem>> problems = calleeProblems(facts, trust, hiddenCode, verdicts);
  std::vector<const std::pair<const std::string, FunctionFacts>*> order;
  for (const auto& kv : facts) order.push_back(&kv);
  std::ranges::sort(order, [](const auto* a, const auto* b) {
    return std::tie(a->second.file, a->second.line, a->second.column, a->second.name, a->first) <
           std::tie(b->second.file, b->second.line, b->second.column, b->second.name, b->first);
  });

  // id: name@place, and #2, #3 ... for further functions shown with the same
  // name and place (lambdas, instances that print alike), in the sorted order.
  std::map<std::string, std::string> ids;
  std::map<std::string, int> seen;
  for (const auto* kv : order) {
    std::string id = kv->second.name + "@" + place(kv->second);
    int n = ++seen[id];
    ids[kv->first] = n == 1 ? id : id + "#" + std::to_string(n);
  }

  std::string out;
  for (const auto* kv : order) {
    const std::string& usr = kv->first;
    const FunctionFacts& f = kv->second;
    const Verdict& v = verdicts.at(usr);
    std::vector<std::string> reasons;
    std::vector<std::string> callees;  // usr
    if (v.kind != Verdict::Kind::trusted) {
      // Today's reason first (the one on stdout), or its callee.
      if (v.kind == Verdict::Kind::notStone && !demotedByCallee(v.reason)) add(reasons, v.reason);
      if (f.local) add(reasons, *f.local);
      for (const std::string& r : f.reasons) add(reasons, r);
      for (const CalleeProblem& p : problems.at(usr)) {
        if (p.usr.empty()) {
          add(reasons, p.text);
        } else if (std::ranges::find(callees, p.usr) == callees.end()) {
          bool cause = v.kind == Verdict::Kind::notStone && p.text == v.reason;
          if (cause) callees.insert(callees.begin(), p.usr);
          else callees.push_back(p.usr);
        }
      }
      if (f.local) add(reasons, kBetweenFunctions);
    }
    out += "{\"name\": " + jsonString(f.name) + ", \"loc\": " + jsonString(place(f)) +
           ", \"verdict\": " + jsonString(verdictWord(v)) + ", \"reasons\": [";
    for (std::size_t i = 0; i < reasons.size(); ++i) {
      ReasonInfo info = describeReason(reasons[i]);
      out += i == 0 ? "" : ", ";
      out += "{\"rule\": " + jsonString(info.rule) + ", \"kind\": " + jsonString(info.kind) +
             ", \"text\": " + jsonString(reasons[i]);
      if (!info.field.empty())
        out += ", \"field\": " + jsonString(info.field) + ", \"class\": " + jsonString(info.cls) +
               ", \"inner_field\": " + jsonString(info.innerField) + ", \"inner_class\": " + jsonString(info.innerClass);
      if (!info.macro.empty()) out += ", \"macro\": " + jsonString(info.macro);
      if (!info.help.empty()) out += ", \"help\": " + jsonString(info.help);
      out += "}";
    }
    out += "], \"callees\": [";
    for (std::size_t i = 0; i < callees.size(); ++i) {
      out += (i == 0 ? "" : ", ") + jsonString(ids.at(callees[i]));
    }
    out += "], \"id\": " + jsonString(ids.at(usr)) + "}\n";
  }
  return out;
}

}  // namespace pork
