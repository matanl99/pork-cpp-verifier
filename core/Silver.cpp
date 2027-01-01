#include "Silver.hpp"
#include "Diamond.hpp"

#include "Assumptions.hpp"
#include "Reasons.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <atomic>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace pork {

namespace {

// Defines put before a program, after the `#define PORK_REACH_` lines a
// reachability program starts with (the provers know it by them).
std::string withDefines(const std::string& defines, const std::string& program) {
  std::size_t at = 0;
  while (program.compare(at, 19, "#define PORK_REACH_") == 0) {
    std::size_t end = program.find('\n', at);
    if (end == std::string::npos) break;
    at = end + 1;
  }
  return program.substr(0, at) + defines + program.substr(at);
}

std::string basename(const std::string& path) {
  auto slash = path.find_last_of('/');
  return slash == std::string::npos ? path : path.substr(slash + 1);
}

// SLV-2: whether the unit a translation comes from takes plain char as
// unsigned. One program holds one plain char (the line it starts with), so
// translations from units that differ there are never joined: a char of -1
// in one would be 255 in the proof.
bool charUnsigned(const CFunction& c) {
  return std::ranges::any_of(c.decls, [](const auto& d) { return d.first == "pork_char_unsigned"; });
}
// SLV-2, SLV-149. Keep translator diagnostics local to the translator.
// Only a decision backed by a rule can put a form outside Silver.
std::string unsupportedForm(std::string form) {
  constexpr std::string_view separate = " (not translated: the model's objects are separate)";
  if (form.ends_with(separate)) {
    form.resize(form.size() - separate.size());
    return form + kSeparateObjects;
  }

  // A diagnostic may include a rule, an explanation or a suggestion.
  // Keep that detail and say "yet" only once.
  for (std::string_view suffix : {" (not translated yet)", " (not translated)", " is not supported yet",
                                  " is not translated yet", " is not supported", ", not translated yet",
                                  "; not translated yet"}) {
    const auto at = form.rfind(suffix);
    if (at == std::string::npos) continue;
    const auto end = at + suffix.size();
    if (end == form.size() || form[end] == ')' || form[end] == ';' || form[end] == ' ') {
      form.erase(at, suffix.size());
      break;
    }
  }
  // The suggestion follows the complete sentence about the missing form.
  for (std::string_view detail : {"; give the function internal linkage", ": a call through it dispatches"}) {
    if (const auto at = form.find(detail); at != std::string::npos)
      return kUnhandledForm + form.insert(at, " yet");
  }
  std::string hint;
  if (form.contains("std::ranges::min_max_result<"))
    hint = ". Use indices to keep track of the minimum and maximum";
  return kUnhandledForm + form + " yet" + hint;
}

std::string charMix(const std::string& a, const CFunction& ca, const std::string& b) {
  return "plain char is " + std::string(charUnsigned(ca) ? "unsigned" : "signed") + " in " + a + " and " +
         (charUnsigned(ca) ? "signed" : "unsigned") + " in " + b +
         " (-fsigned-char, -funsigned-char): one proof cannot take it both ways";
}

// En anropad funktion med PORK_POST används modulärt: bara dess kontrakt.
bool modular(const FunctionFacts& f) {
  // A proof domain is never a call precondition. Include the executable
  // definition so the caller checks the actual arguments independently.
  return f.c && *f.c && !(*f.c)->contract.empty() && (*f.c)->proofDomain.empty();
}

// Funktionen och allt den anropar som har en översättning att ta med, i
// besöksordning (roten först). Betrodda och odefinierade anrop har ingen:
// de går till kontrakt i contracts/. Funktioner med PORK_POST tas med som
// kontraktsversion, och det de i sin tur anropar följs inte.
// Metod (usr) -> gränssnittskontraktet i kontraktsfilen.
using ContractMap = std::map<std::string, const FunctionFacts*>;

ContractMap contractsOf(const FactsMap& facts, const std::map<std::string, Verdict>& verdicts) {
  ContractMap out;
  for (const auto& [usr, f] : facts)
    if (!f.contractFor.empty() && verdicts.at(usr).kind != Verdict::Kind::notStone) out.emplace(f.contractFor, &f);
  return out;
}

// Metodens namn för ett gränssnittskontrakt ("IClock::now").
std::string contractedName(const FunctionFacts& contract) {
  if (contract.c && *contract.c)
    if (auto it = (*contract.c)->contracts.find((*contract.c)->name); it != (*contract.c)->contracts.end())
      return it->second;
  return contract.name;
}

// SLV-190: the "method" of the destructors a polymorphic owner may run.
constexpr std::string_view kDestroysUnknown = "~";

// Kända implementationer av en virtuell metod: den själv (om definierad) och overrides.
std::vector<const FunctionFacts*> implementations(const FactsMap& facts, const std::string& method) {
  std::vector<const FunctionFacts*> out;
  for (const auto& [usr, f] : facts)
    if (f.contractFor.empty() && (usr == method || f.overrides.contains(method))) out.push_back(&f);
  return out;
}

// Var root anropar target: platsen för root:s anrop av target, eller för
// det anrop i root som leder dit ("fil:rad through 'h'"). "" om okänt.
std::string callSiteOf(const FactsMap& facts, const FunctionFacts& root, const FunctionFacts& target) {
  if (auto it = root.callees.find(target.usr); it != root.callees.end()) return it->second.at;
  for (const auto& [first, callee] : root.callees) {
    if (callee.at.empty()) continue;
    std::vector<std::string> todo{first};
    std::set<std::string> seen{root.usr, first};
    for (std::size_t i = 0; i < todo.size(); ++i) {
      auto it = facts.find(todo[i]);
      if (it == facts.end()) continue;
      for (const auto& [usr, c] : it->second.callees) {
        if (usr == target.usr) return callee.at + " through '" + callee.name + "'";
        if (seen.insert(usr).second) todo.push_back(usr);
      }
    }
  }
  return "";
}

std::vector<const FunctionFacts*> closure(const FactsMap& facts, const ContractMap& contracts,
                                          const FunctionFacts& root, bool contractOnly = false) {
  std::vector<const FunctionFacts*> order{&root};
  std::set<std::string> seen{root.usr};
  auto visit = [&](const std::string& usr) {
    auto it = facts.find(usr);
    if (it == facts.end() || it->second.trusted || !seen.insert(usr).second) return;
    order.push_back(&it->second);
  };
  for (std::size_t i = 0; i < order.size(); ++i) {
    if ((i == 0 && contractOnly) || (i > 0 && modular(*order[i]))) {  // bara det kontraktet (PRE/POST/invarianter) anropar
      for (const std::string& usr : (*order[i]->c)->contractCallees) visit(usr);
      continue;
    }
    for (const auto& [usr, callee] : order[i]->callees) {
      if (order[i]->c && *order[i]->c && (*order[i]->c)->throwOnly.contains(usr)) continue;  // STN-83
      if (usr.starts_with(kDispatchPrefix)) {  // gränssnittskontraktet, aldrig en implementation
        if (auto it = contracts.find(usr.substr(kDispatchPrefix.size())); it != contracts.end()) visit(it->second->usr);
        continue;
      }
      // SLV-159: a task the translation runs as a call at its start.
      if (usr.starts_with(kAsyncPrefix)) {
        visit(usr.substr(kAsyncPrefix.size()));
        continue;
      }
      visit(usr);
    }
    if (order[i]->c && *order[i]->c) {  // typinvarianter som villkoren anropar (oöversatt: fel nedan)
      for (const std::string& usr : (*order[i]->c)->contractCallees) visit(usr);
      for (const std::string& usr : (*order[i]->c)->devirtualized) visit(usr);  // SLV-190
    }
  }
  return order;
}

// The finding that is reported: a call with no contract first; then the
// first run-time error, before a finding
// of the model (a loop bound, SLV-81; a container that may grow beyond the
// model): with both in one proof, the error is the program's and the limit
// only says where the model ends (SLV-145). Then the first loop bound
// before another finding of the model. reasonFor and the counterexample
// take the same one.
const ProofFailure& reportedFailure(const std::vector<ProofFailure>& all) {
  // A call with no contract gives any result, so the other findings may
  // come from a value no run has: the missing contract is the answer.
  auto missing = std::ranges::find_if(all, [](const ProofFailure& f) { return !f.missingFunction.empty(); });
  if (missing != all.end()) return *missing;
  auto error = std::ranges::find_if(all, [](const ProofFailure& f) { return !modelFinding(f.description); });
  if (error != all.end()) return *error;
  auto first = std::ranges::find_if(all, [](const ProofFailure& f) { return !f.description.starts_with(kLoopBoundFailure); });
  return first != all.end() ? *first : all.front();
}

// SLV-132: an index that may be out of range in a container with at(): at()
// throws std::out_of_range there, a defined error at run time instead of
// undefined behaviour. A tip, not a way to silver (a reachable throw is a
// run-time error too, SLV-43).
std::string atTip(const std::string& description) {
  static constexpr std::string_view kContainers[] = {"std::vector", "std::array", "std::string", "std::deque",
                                                     "std::string_view"};
  for (std::string_view c : kContainers)
    if (description == "precondition of '" + std::string(c) + "::operator[]': index < size()" ||
        description == "precondition of '" + std::string(c) + "::operator[]': index <= size()")  // std::string
      return " (prove it, or use at() to throw std::out_of_range instead)";
  return "";
}

// SLV-133: a division that may fail (by zero, or INT_MIN / -1), in the words
// of either prover.
bool divisionOverflow(const std::string& d) {
  return d.starts_with("arithmetic overflow on signed /") || d.starts_with("arithmetic overflow on signed %") ||
         d.starts_with("arithmetic overflow on modulus") || d.starts_with("arithmetic overflow on signed division") ||
         d.starts_with("result of signed mod is not representable");
}

bool divisionFailure(const std::string& d) {
  return d.starts_with("division by zero") || divisionOverflow(d);
}

// SLV-81: varvräknaren och bevisarens unwinding assertion kan ge samma fynd
// om loopgränsen (samma rad): ett fynd.
// SLV-145: two findings with the same text at the same place are one. A
// statement that is several checks of the model with one text (each value
// of `s << a << b << c` against the room of the stream) would otherwise be
// listed and counted once per check.
std::vector<ProofFailure> distinctFailures(const std::vector<ProofFailure>& all) {
  std::vector<ProofFailure> failures;
  for (const ProofFailure& f : all) {
    // The local counter knows the actual budget. The prover only names
    // the default, and may report it before or after the counter.
    if (f.proverUnwind && f.line && std::ranges::any_of(all, [&](const ProofFailure& g) {
          return !g.proverUnwind && g.description.starts_with(kLoopBoundFailure) && g.file == f.file && g.line == f.line;
        }))
      continue;
    if (std::ranges::none_of(failures, [&](const ProofFailure& g) {
          return g.description == f.description && g.file == f.file && g.line == f.line &&
                 g.missingFunction == f.missingFunction;
        }))
      failures.push_back(f);
  }
  return failures;
}

std::string findingText(const ProofFailure& f, const std::map<std::string, std::string>& contracts) {
  if (!f.missingFunction.empty()) {
    auto it = contracts.find(f.missingFunction);
    return "no contract for '" + (it != contracts.end() ? it->second : f.missingFunction) + "'";
  }
  return f.description + atTip(f.description);
}

// SLV-145: every finding, "file:line: description", in the prover's order.
std::vector<std::string> findingsFor(const std::vector<ProofFailure>& all,
                                     const std::map<std::string, std::string>& contracts) {
  std::vector<std::string> out;
  for (const ProofFailure& f : distinctFailures(all))
    out.push_back((f.file.empty() || !f.missingFunction.empty() ? std::string()
                                                                 : basename(f.file) + ":" + std::to_string(f.line) + ": ") +
                  findingText(f, contracts));
  return out;
}

// The findings of findingsFor, one to one, in parts.
std::vector<Verdict::FindingPart> findingPartsFor(const std::vector<ProofFailure>& all,
                                                  const std::map<std::string, std::string>& contracts) {
  std::vector<Verdict::FindingPart> out;
  for (const ProofFailure& f : distinctFailures(all)) {
    if (!f.missingFunction.empty()) {
      out.push_back({"", 0, findingText(f, contracts), ""});
      continue;
    }
    std::string tip = atTip(f.description);
    if (tip.starts_with(" (") && tip.ends_with(")")) tip = tip.substr(2, tip.size() - 3);
    out.push_back({f.file, f.file.empty() ? 0 : f.line, f.description, tip});
  }
  return out;
}

// SLV-43: the callees whose throw, a failure of `all`, a handler around the
// call in `root` catches; one entry per such failure.
std::vector<std::string> caughtThrow(const FunctionFacts& root, const std::vector<ProofFailure>& all) {
  std::vector<std::string> out;
  for (const ProofFailure& f : all) {
    if (!f.missingFunction.empty()) continue;
    if (f.description.starts_with("throw ") && f.description.ends_with(" is reachable")) {
      if (auto it = root.caughtThrows.find({f.file, f.line}); it != root.caughtThrows.end()) out.push_back(it->second);
      continue;
    }
    // A modeled throw of a standard-library call: the check's own message.
    for (auto it = root.caughtModeledThrows.lower_bound({f.file, f.line, ""});
         it != root.caughtModeledThrows.end() && std::get<0>(it->first) == f.file && std::get<1>(it->first) == f.line;
         ++it)
      if (f.description.starts_with(std::get<2>(it->first))) {
        out.push_back(it->second);
        break;
      }
  }
  return out;
}

// SLV-43: the failures of `all` that are errors of `root`: all but the
// throws in called functions that a handler of root catches.
std::vector<ProofFailure> uncaughtFailures(const FunctionFacts& root, const std::vector<ProofFailure>& all) {
  std::vector<ProofFailure> out;
  for (const ProofFailure& f : all)
    if (caughtThrow(root, {f}).empty()) out.push_back(f);
  return out;
}

// SLV-43: the reason when every failure is such a caught throw.
std::string caughtThrowReason(const std::vector<std::string>& caught) {
  return unsupportedForm("a throw in '" + caught.front() + "' that a handler in this function catches");
}

std::string reasonFor(const std::vector<ProofFailure>& all,
                      const std::map<std::string, std::string>& contracts) {
  // Ett körtidsfel redovisas före loopgränsen (räknaren står först i
  // kroppen, unwinding assertion efter loopen).
  std::vector<ProofFailure> failures = distinctFailures(all);
  const ProofFailure& f = reportedFailure(failures);
  std::string r;
  if (!f.missingFunction.empty()) {
    auto it = contracts.find(f.missingFunction);
    r = "no contract for '" + (it != contracts.end() ? it->second : f.missingFunction) + "'";
  } else {
    r = f.description;
    if (!f.file.empty()) r += " at " + basename(f.file) + ":" + std::to_string(f.line);
    r += atTip(f.description);
  }
  if (failures.size() > 1) r += " (+" + std::to_string(failures.size() - 1) + " more)";
  return r;
}

// SLV-100: skälet när ett program inte bevisades i den här körningen.
const char* const kNotProvedInThisRun = "not proved in this run (not chosen by --silver-function)";

// "prover failed<var>: <meddelande>", eller SLV-100:s skäl.
std::string failedText(const ProverError& e, const std::string& where = "") {
  return e.notRun ? std::string(kNotProvedInThisRun) : "prover failed" + where + ": " + e.message;
}

// SLV-188: the verdict's reason is the prover's failure in `phase`: what
// stopped it, as data, for the report's limit line.
void noteStop(Verdict& v, const ProverError& e, std::string phase, const std::string& reason) {
  if (e.notRun) {
    v.stop.reset();
    return;
  }
  v.stop = ProverStop{std::move(phase), e.tool, hitLimit(e), e.timeoutSeconds, e.budgetSeconds,
                      e.outOfMemoryAt, e.gaveUpAt, reason};
}

// The translation renames C++ names that are keywords in C (`restrict` is
// `restrict_pork` in the program): a finding says the C++ name again.
// Replaces the word c (not part of a longer name) by w everywhere in d.
void replaceWord(std::string& d, const std::string& c, const std::string& w) {
  auto word = [&](std::size_t k) { return std::isalnum(static_cast<unsigned char>(d[k])) || d[k] == '_'; };
  for (std::size_t at = d.find(c); at != std::string::npos; at = d.find(c, at)) {
    bool alone = (at == 0 || !word(at - 1)) && (at + c.size() == d.size() || !word(at + c.size()));
    if (alone) d.replace(at, c.size(), w);
    at += alone ? w.size() : c.size();
  }
}

std::string cxxNames(std::string d) {
  for (const char* w : {"restrict", "typeof_unqual", "typeof"}) replaceWord(d, std::string(w) + "_pork", w);
  return d;
}

std::vector<ProofResult> proveAll(const std::vector<std::string>& programs, IProver& prover, unsigned jobs,
                                  const std::vector<ProofBudget*>& clocks, const std::vector<bool>& run = {},
                                  const std::function<void(std::size_t, std::size_t)>& progress = {},
                                  const ProofDone& finished = {}) {
  auto results = runPrograms(programs, prover, jobs, run, progress, clocks, finished);
  for (ProofResult& r : results)
    if (r)
      for (ProofFailure& f : *r) f.description = cxxNames(std::move(f.description));
  return results;
}

// SLV-89: the line at the end of "the loop at line 141".
unsigned long roundLine(const std::string& round) {
  std::size_t p = round.find_last_not_of("0123456789");
  std::string digits = p == std::string::npos ? round : round.substr(p + 1);
  return digits.empty() || digits.size() > 9 ? 0 : std::stoul(digits);
}

// SLV-16, SLV-89, SLV-192: locate possible sources of cost in the parts
// whose bodies run. The function proved comes first, then the inlined
// ones, each in the order of their lines.
std::vector<std::string> locatedHintsOf(const std::vector<const CFunction*>& parts,
                                        const std::set<const CFunction*>& asContract,
                                        const std::map<const CFunction*, const FunctionFacts*>& facts,
                                        std::set<std::string> CFunction::* which = &CFunction::openRounds) {
  std::vector<std::string> out;
  std::vector<std::pair<unsigned long, std::string>> rest;
  const auto& root = *facts.at(parts.front());
  for (const auto* c : parts) {
    if (asContract.contains(c)) continue;
    for (const auto& text : c->*which) {
      if (c == parts.front()) out.push_back(text);
      else rest.emplace_back(roundLine(text), hintLocation(text, root, *facts.at(c)));
    }
  }
  std::ranges::stable_sort(out, {}, roundLine);
  std::ranges::stable_sort(rest, {}, &decltype(rest)::value_type::first);
  for (auto& [line, text] : rest)
    if (std::ranges::find(out, text) == out.end()) out.push_back(std::move(text));
  return out;
}

}  // namespace

std::string hintLocation(std::string text, const FunctionFacts& root, const FunctionFacts& source) {
  if (&root == &source) return text;
  if (!source.file.empty() && source.file != root.file) {
    auto at = text.rfind(" at line ");
    if (at != std::string::npos) {
      auto file = basename(source.file);
      if (file == basename(root.file)) file = source.file;
      text.replace(at, 9, " at " + file + ":");
    }
  }
  return text + " (in " + source.name + ")";
}

static void declarations(const Bodies& parts, std::string& program, std::set<std::string>& declared) {
  for (const auto* c : parts)
    for (const auto& [key, text] : c->decls)
      if (declared.insert(key).second) program += text;
}

static void prototypes(const Bodies& parts, std::string& program) {
  for (const auto* c : parts) program += c->prototype;
}

std::expected<std::string, std::string> comparisonProgram(const Bodies& parts) {
  std::map<std::string, std::string> types;
  std::set<std::string> names, declared;
  for (const auto* c : parts) {
    if (charUnsigned(*c) != charUnsigned(*parts.front())) return std::unexpected("plain char mismatch");
    if (!names.insert(c->name).second) return std::unexpected("ambiguous translated function name");
    for (const auto& [key, text] : c->decls)
      if (!types.emplace(key, text).second && types.at(key) != text)
        return std::unexpected("incompatible declarations for " + key);
  }
  std::string program = "#define PORK_DIAMOND_QUERY 1\n";
  declarations(parts, program, declared);
  prototypes(parts, program);
  for (const auto* c : parts)
    program += c->comparison.executable.empty() ? c->definition : c->comparison.executable;
  return program;
}

namespace {

bool hasWitness(const ProofResult& sat) {
  return sat && sat->size() == 1 && sat->front().description == kSatisfiableMarker &&
         sat->front().missingFunction.empty();
}

// SLV-20: without a witness, a loop cut short in the self-test can hide
// satisfying inputs in either model. Only a completed search rules them out.
std::string noWitnessReason(const std::vector<ProofFailure>& sat, unsigned bound) {
  std::vector<ProofFailure> limits;
  for (const auto& f : sat)
    if (f.description.starts_with(kLoopBoundFailure)) limits.push_back(f);
  if (!limits.empty()) return reasonFor(limits, {});
  if (bound)
    return "preconditions cannot hold within the model's bounds (--vector-bound " + std::to_string(bound) +
           "): they need larger inputs (raise --vector-bound), or contradict each other";
  return "preconditions can never hold (PORK_PRE, leading asserts and invariants contradict each other)";
}

void recoverSelfTest(ProofResult& self, const ProofResult& domain) {
  if (!self && !self.error().notRun && !self.error().outOfMemoryAt &&
      (self.error().timedOut || self.error().gaveUpAt) && hasWitness(domain))
    self = domain;
}

struct SilverRun {
  const FactsMap& facts;
  std::map<std::string, Verdict>& verdicts;
  IProver& prover;
  unsigned jobs;
  const std::function<bool(const FunctionFacts&)>& wanted;
  const std::function<bool(const FunctionFacts&)>& chosen;
  const std::function<void(std::size_t, std::size_t)>& progress;
  const std::map<std::string, bool>& receiptCharUnsigned;
  unsigned budgetSeconds;
  bool safetyFirst;
  std::set<std::string>* attempted;
  const std::set<std::string>* roots;
  const ProofFinished& proofDone;

  struct Lsp {
    std::size_t proof;
    std::string method;  // gränssnittsmetoden vars kontrakt bevisas
  };
  struct Job {
    Verdict* verdict;
    std::vector<const CFunction*> parts;
    std::map<std::string, std::string> contracts;
    std::vector<const FunctionFacts*> relies;  // vars eftervillkor beviset bygger på
    std::size_t proof;                       // index i programs
    std::optional<std::size_t> selfTest;     // självtestet av förvillkoren, om några
    std::vector<Lsp> lsp;                    // Liskov-bevisen (implementationen mot kontrakten)
    // Implementationer bakom dispatchande anrop: kontraktet gäller bara om de
    // är bevisade (sin kod och kontraktet). Par (implementation, metod).
    std::vector<std::pair<const FunctionFacts*, std::string>> implementations;
    const FunctionFacts* root;  // funktionen som bevisas
    std::optional<std::size_t> reachTest = {};  // självtestet av räckvidden
    // Anropade funktioner vars kropp ingår i beviset (inte som kontrakt).
    std::vector<std::pair<const CFunction*, std::string>> inlined = {};  // med C++-namnet
    // Parts that are in the proof only as a contract: their bodies do not run there.
    std::set<const CFunction*> asContract = {};
    // the proof that the root is a strict weak order (CFunction::order).
    std::optional<std::size_t> orderProof = {};
    // SLV-125: the results are those of the program with its loops unrolled.
    bool unrolled = false;
    // SLV-125: the called functions' induction loops are unrolled in the results.
    bool calleesUnrolled = false;
    std::optional<std::string> probe{}, uniqueness{}, exitGuard{};
    std::optional<std::size_t> domainTest{};
    ProofBudget* clock = nullptr;
  };
  std::vector<Job> work{};
  // Stable addresses across all batches. Each program belongs to the root
  // being checked, including inlined code and speculative retries.
  std::deque<ProofBudget> clocks{};
  std::vector<ProofBudget*> mainClocks{}, domainClocks{};
  std::vector<std::string> domainTests{};
  std::vector<std::string> programs{};
  std::vector<const FunctionFacts*> todo{};
  std::vector<bool> run{};
  std::vector<ProofResult> results{}, witnesses{};

  struct SilverInA {
    Assumptions assumptions;
    unsigned sizeBound;
    bool silver;
    std::string provedFor;
  };

  void planProofs();
  void selectPrograms();
  void provePrograms();
  bool witnessed(const Job& job) const { return hasWitness(witnesses[*job.domainTest]); }
  static std::set<std::size_t> reachedIn(const ProofResult& r, const CFunction& c);
  static bool boundedInputs(const Job& job);
  static unsigned boundOf(const Job& job);
  std::set<std::size_t> evaluateVerdicts();
  void checkProofDependencies(const std::map<std::string, std::size_t>& jobOfUsr,
                              const std::map<const Verdict*, SilverInA>& silverInA,
                              const std::map<const Verdict*, Assumptions>& stoneAssumed);
  void suggestBounds();
  void nameCallResults();
  void listUncheckedChecks();
  std::vector<ContractProbe> collectContractProbes(const std::set<std::size_t>& unboundedByB);
};

void SilverRun::planProofs() {
  // the functions that something orders by (only they get the proof).
  std::set<std::string> ordered;
  for (const auto& [usr, g] : facts)
    for (const auto& [calleeUsr, callee] : g.callees)
      if (calleeUsr.starts_with(kOrderPrefix)) ordered.insert(calleeUsr.substr(kOrderPrefix.size()));
  const ContractMap interfaceContracts = contractsOf(facts, verdicts);

  // Urvalet (`wanted`, --only) anger vilka bevis som startas. De eftervillkor
  // och implementationer ett bevis bygger på läggs till i listan när beviset
  // byggs, så att en vald funktion får samma dom som i hela programmet.
  auto candidate = [&](const FunctionFacts& f) {
    // SLV-62: en consteval-funktion körs bara av kompilatorn, där UB är ett
    // kompileringsfel ([expr.const]): ingen Silver-dom, Stone-domen står kvar.
    return verdicts.at(f.usr).kind == Verdict::Kind::stone && f.contractFor.empty() &&  // kontraktet själv bevisas inte
           !f.isConsteval;
  };
  std::set<const FunctionFacts*> queued;
  auto enqueue = [&](const FunctionFacts* g) {
    if (candidate(*g) && queued.insert(g).second) todo.push_back(g);
  };
  for (const auto& [usr, f] : facts) {
    if (roots != nullptr) {
      if (roots->contains(usr)) enqueue(&f);
      continue;
    }
    // Implementationer av kontrakterade metoder bevisas alltid: anropare bygger på dem.
    bool implements = false;
    for (const auto& [m, c] : interfaceContracts) implements = implements || m == usr || f.overrides.contains(m);
    if (!wanted || wanted(f) || implements) enqueue(&f);
  }

  for (std::size_t k = 0; k < todo.size(); ++k) {
    const FunctionFacts& f = *todo[k];
    // STN-177 applies even when the algorithm itself has no translation.
    // Include its comparator before a translation failure can skip the job.
    for (const auto& [id, callee] : f.callees)
      if (id.starts_with(kOrderPrefix))
        if (auto it = facts.find(id.substr(kOrderPrefix.size())); it != facts.end())
          enqueue(&it->second);
    Verdict& v = verdicts.at(f.usr);

    std::vector<const CFunction*> parts;
    std::vector<const FunctionFacts*> relies;
    std::vector<std::pair<const FunctionFacts*, std::string>> impls;
    std::set<const CFunction*> asContract;
    std::map<const CFunction*, std::string> names;
    for (const FunctionFacts* g : closure(facts, interfaceContracts, f)) {
      std::string who = g == &f ? "" : " '" + g->name + "'";
      // A type invariant or another function a contract calls is not a
      // call in Stone's graph, so it may itself not be Stone (calling a
      // function with no definition here): it is not proved and has no
      // place in the program.
      if (auto gv = verdicts.find(g->usr); g != &f && gv != verdicts.end() && gv->second.kind == Verdict::Kind::notStone) {
        v.reason = "relies on" + who + ", which is not stone (a type invariant or a function a contract calls)";
        break;
      }
      if (!g->c) {
        v.reason = unsupportedForm(g == &f ? "this function" : who.substr(1));
        break;
      }
      if (!*g->c) {
        // En anropad funktion: bara namnet och var f anropar den (eller den
        // funktion som når den), inte dess hinder; de står i dess egen dom.
        // SLV-105: modellens gräns är inget översättningsfel.
        const std::string& e = g->c->error();
        bool limit = e.starts_with(kModelLimit);
        if (g == &f) {
          v.reason = limit ? e.substr(kModelLimit.size()) : unsupportedForm(e);
        } else {
          std::string at = callSiteOf(facts, f, *g);
          v.reason = (limit ? who.substr(1) + " does not fit the model" : unsupportedForm(who.substr(1))) +
                     (at.empty() ? "" : " (called at " + at + ")");
        }
        break;
      }
      // SLV-246: a declared exit needs the exact modular dependency.
      // An indirect call or a declaration from another unit may have
      // reached this point without a translated exceptional continuation.
      const CFunction& body = **g->c;
      if (g == &f || !modular(*g)) {
        for (const auto& [usr, type] : body.exitCalls) {
          auto target = facts.find(usr);
          // SLV-249: a function of a receipt, called by its exceptional
          // contract, whose type the translation took from the receipt.
          if (target == facts.end() && g->callees.contains(usr) && receiptCharUnsigned.contains(usr)) continue;
          if (!g->callees.contains(usr) || target == facts.end() || target->second.trusted ||
              target->second.usr == f.usr || !modular(target->second) || (*target->second.c)->exitType != type) {
            v.reason = unsupportedForm("missing exceptional contract for " + type);
            break;
          }
        }
        if (!v.reason.empty()) break;
        for (const auto& edge : g->callees) {
          auto target = facts.find(edge.first);
          if (target != facts.end() && target->second.c && *target->second.c &&
              !(*target->second.c)->exitType.empty() && !body.exitCalls.contains(edge.first)) {
            v.reason = unsupportedForm("call without an exceptional continuation for " + target->second.name);
            break;
          }
        }
        if (!v.reason.empty()) break;
      }
      parts.push_back(&**g->c);
      names.emplace(&**g->c, g->name);
      // STN-228: a receipt's contract is read as the program reads plain char.
      for (const auto& [calleeUsr, callee] : g->callees)
        if (auto r = receiptCharUnsigned.find(calleeUsr);
            v.reason.empty() && !facts.contains(calleeUsr) && r != receiptCharUnsigned.end() &&
            r->second != charUnsigned(*parts.front()))
          v.reason = kMixedChar +
                     charMix("'" + f.name + "'", *parts.front(), "the receipt's contract of '" + callee.name + "'");
      if (!v.reason.empty()) break;
      if (!g->contractFor.empty()) {
        asContract.insert(&**g->c);
        continue;
      }
      if (g != &f && modular(*g)) {
        relies.push_back(g);
        asContract.insert(&**g->c);
        continue;
      }
      for (const auto& [calleeUsr, callee] : g->callees)
        if (calleeUsr.starts_with(kDispatchPrefix)) {
          std::string m = calleeUsr.substr(kDispatchPrefix.size());
          if (!interfaceContracts.contains(m)) continue;
          // Också f själv, så att SLV-18 ser
          // självcykeln (`int Wrap::now() { return inner.now(); }`).
          for (const FunctionFacts* i : implementations(facts, m))
            impls.emplace_back(i, contractedName(*interfaceContracts.at(m)));
        }
    }
    if (!v.reason.empty()) continue;
    // SLV-190: a std::unique_ptr<T> that may own an object of any class
    // derived from T destroys it with a destructor the proof does not see:
    // the class's own, or an implicit one that runs those of its members.
    // Every user-provided destructor of the program shall be Silver.
    if (std::ranges::any_of(parts, [](const CFunction* c) { return c->destroysPolymorphic; }))
      for (const auto& [usr, g] : facts)
        if (g.contractFor.empty() && g.name.find("::~") != std::string::npos)
          impls.emplace_back(&g, std::string(kDestroysUnknown));
    for (const CFunction* c : parts)
      if (charUnsigned(*c) != charUnsigned(*parts.front())) {
        v.reason = kMixedChar +
                   charMix("'" + f.name + "'", *parts.front(), "'" + names[c] + "'");
        break;
      }
    if (!v.reason.empty()) continue;
    for (const FunctionFacts* g : relies) enqueue(g);
    for (const auto& [g, method] : impls) enqueue(g);

    // Typer och kontraktsprototyper (en gång var, beroendeordningen bevaras),
    // sedan alla prototyper, definitioner och sist rotens ingång.
    // SLV-127: the root's search loops are its proof's; called, they are unrolled.
    std::string program = (parts.front()->searchLoops || parts.front()->accumulatorInduction) ? "#define " + rootMacro(parts.front()->name) + " 1\n" : "";
    std::set<std::string> declared;
    std::map<std::string, std::string> contracts;
    declarations(parts, program, declared);
    for (const auto* c : parts) contracts.insert(c->contracts.begin(), c->contracts.end());
    v.contractUsrs.clear();
    for (const CFunction* c : parts)
      for (const auto& [cName, usr] : c->contractUsrs) {
        auto name = contracts.find(cName);
        if (name == contracts.end()) continue;
        auto [it, fresh] = v.contractUsrs.emplace(name->second, usr);
        if (!fresh && it->second != usr) it->second.clear();
      }
    // Ärvda förvillkor: kontraktets __pre (med dess typer och villkor), annars 1.
    for (const CFunction* c : parts)
      for (const auto& [macro, method] : c->inherits) {
        if (!declared.insert("#define " + macro).second) continue;
        auto it = interfaceContracts.find(method);
        if (it == interfaceContracts.end() || !it->second->c || !*it->second->c) {
          program += "#define " + macro + "(...) 1\n";
          continue;
        }
        const CFunction& ic = **it->second->c;
        if (charUnsigned(ic) != charUnsigned(*parts.front()) && v.reason.empty())
          v.reason = kMixedChar +
                     charMix("'" + f.name + "'", *parts.front(), "the interface contract '" + it->second->name + "'");
        for (const auto& [key, text] : ic.decls)
          if (declared.insert(key).second) program += text;
        if (declared.insert("predicates:" + ic.name).second) program += ic.predicates;
        program += "#define " + macro + " " + ic.name + "__pre\n";
      }
    // Externa anrop utan översättning i programmet: till kontraktet.
    std::set<std::string> defined;
    for (const CFunction* c : parts) defined.insert(c->name);
    for (const CFunction* c : parts)
      for (const auto& [name, contract] : c->externals)
        if (!contract.empty() && !defined.contains(name) && declared.insert("#define " + name).second)
          program += "#define " + name + " " + contract + "\n";
    for (const CFunction* c : parts)
      for (const auto& [name, decl] : c->bodiless)
        if (!defined.contains(name) && declared.insert("bodiless " + name).second) program += decl;
    prototypes(parts, program);
    // Reuse Silver's declarations. The probe never executes the root.
    // Include only helpers reached by its contract. A modular stub can
    // invent a result, so it cannot supply an existential witness.
    std::optional<std::string> probe, uniqueness, exitGuard;
    if (!parts.front()->goldEntry.empty()) {
      probe = program;
      for (const auto* g : closure(facts, interfaceContracts, f, true)) {
        if (g == &f) continue;
        if (asContract.contains(&**g->c)) {
          probe.reset();
          break;
        }
        *probe += (**g->c).definition;
      }
      if (probe && !parts.front()->uniqueEntry.empty()) uniqueness = *probe + parts.front()->uniqueEntry;
      // GLD-8: the guard question needs only the preconditions.
      if (probe && !parts.front()->exitGuardEntry.empty()) exitGuard = *probe + parts.front()->exitGuardEntry;
      if (probe && parts.front()->goldEntry == kNoNormalExit) probe.reset();
      else if (probe) *probe += parts.front()->goldEntry;
    }
    for (const CFunction* c : parts) program += asContract.contains(c) ? c->contract : c->definition;

    // Liskov: samma program, plus kontraktets villkor och en egen ingång.
    std::vector<Lsp> lsp;
    for (const auto& [method, entry] : parts.front()->lsp) {
      auto it = interfaceContracts.find(method);
      if (it == interfaceContracts.end() || !it->second->c || !*it->second->c) {
        // Metoden har ett kontrakt som inte är
        // Stone eller inte översattes: implementationen är inte prövad mot det.
        for (const auto& [usr, g] : facts)
          if (g.contractFor == method && v.reason.empty()) {
            v.kind = Verdict::Kind::stone;
            v.reason = "the interface contract '" + g.name +
                       "' is not stone or not translated: the implementation is not proved to keep it";
          }
        continue;
      }
      const CFunction& ic = **it->second->c;
      if (charUnsigned(ic) != charUnsigned(*parts.front()) && v.reason.empty())
        v.reason = kMixedChar +
                   charMix("'" + f.name + "'", *parts.front(), "the interface contract '" + it->second->name + "'");
      std::string p = program;
      std::set<std::string> more = declared;
      for (const auto& [key, text] : ic.decls)
        if (more.insert(key).second) p += text;
      if (more.insert("predicates:" + ic.name).second) p += ic.predicates;
      lsp.push_back({programs.size(), contractedName(*it->second)});
      programs.push_back(p + entry);
    }

    if (!v.reason.empty()) {
      programs.resize(programs.size() - lsp.size());
      continue;
    }
    std::optional<std::size_t> selfTest;
    bool anyInherited = false;
    for (const auto& [macro, method] : parts.front()->inherits) anyInherited = anyInherited || interfaceContracts.contains(method);
    if (!parts.front()->satisfiable.empty() && (!parts.front()->inheritsOnly || anyInherited)) {
      selfTest = programs.size();
      programs.push_back(program + parts.front()->satisfiable);
    }
    // Rotens satser och satserna i varje anropad funktion vars
    // kropp ingår i beviset ska nås (markörerna slås på per funktion).
    std::vector<std::pair<const CFunction*, std::string>> inlined;
    for (std::size_t j = 1; j < parts.size(); ++j)
      if (!asContract.contains(parts[j]) && !parts[j]->reach.empty()) inlined.emplace_back(parts[j], names[parts[j]]);
    std::optional<std::size_t> reachTest;
    if (!parts.front()->reach.empty() || !inlined.empty()) {
      reachTest = programs.size();
      std::string macros = "#define " + reachMacro(parts.front()->name) + " 1\n";
      for (const auto& [c, n] : inlined) macros += "#define " + reachMacro(c->name) + " 1\n";
      programs.push_back(macros + program + parts.front()->entry);
    }
    std::optional<std::size_t> orderProof;
    if (!parts.front()->order.empty() && ordered.contains(f.usr)) {
      orderProof = programs.size();
      programs.push_back(program + parts.front()->order);
    }
    std::optional<std::size_t> domainTest;
    if (!parts.front()->proofDomain.empty()) {
      domainTest = domainTests.size();
      domainTests.push_back(kApplyProofBound + program + parts.front()->satisfiable);
    }
    program += parts.front()->entry;
    work.push_back({&v, std::move(parts), std::move(contracts), std::move(relies), programs.size(), selfTest,
                    std::move(lsp), std::move(impls), &f, reachTest, std::move(inlined), asContract, orderProof});
    if (budgetSeconds) {
      auto* clock = &clocks.emplace_back(budgetSeconds);
      work.back().clock = clock;
      mainClocks.resize(programs.size() + 1, clock);
      if (domainTest) domainClocks.push_back(clock);
    }
    work.back().domainTest = domainTest;
    work.back().probe = std::move(probe);
    work.back().uniqueness = std::move(uniqueness);
    work.back().exitGuard = std::move(exitGuard);
    programs.push_back(std::move(program));
  }
}

void SilverRun::selectPrograms() {
  // SLV-100: vilka program bevisaren kör. De valda funktionerna och, som en
  // fixpunkt, det deras bevis bygger på (eftervillkor och implementationer
  // bakom dispatch): de måste vara bevisade för att det valda ska bli silver.
  if (chosen) {
    std::set<const FunctionFacts*> prove;
    // A selected caller can lack a Job and still require an order proof.
    for (const auto* root : todo)
      if (chosen(*root)) prove.insert(root);
    for (bool grew = true; grew;) {
      grew = false;
      for (const Job& job : work) {
        if (!prove.contains(job.root)) continue;
        for (const FunctionFacts* g : job.relies) grew = prove.insert(g).second || grew;
        for (const auto& [g, method] : job.implementations) grew = prove.insert(g).second || grew;
      }
      // the comparators the chosen ones order by.
      for (const FunctionFacts* p : std::vector<const FunctionFacts*>(prove.begin(), prove.end()))
        for (const auto& [usr, callee] : p->callees)
          if (usr.starts_with(kOrderPrefix))
            if (auto it = facts.find(usr.substr(kOrderPrefix.size())); it != facts.end())
              grew = prove.insert(&it->second).second || grew;
    }
    run.assign(programs.size(), false);
    for (const Job& job : work) {
      if (!prove.contains(job.root)) continue;
      if (attempted) attempted->insert(job.root->usr);
      run[job.proof] = true;
      if (job.selfTest) run[*job.selfTest] = true;
      if (job.reachTest) run[*job.reachTest] = true;
      for (const Lsp& l : job.lsp) run[l.proof] = true;
      if (job.orderProof) run[*job.orderProof] = true;
    }
  }
}

void SilverRun::provePrograms() {
  // WitnessProbe only ordinary model-A self-tests. Keep programs intact for
  // induction retries, larger models and proof-range validation.
  struct WitnessProbe {
    std::size_t id;
    const Job* job;
  };
  std::vector<WitnessProbe> witnessProbes;
  for (const auto& job : work) {
    if ((!run.empty() && !run[job.proof]) || !job.parts.front()->entry.contains("#ifdef PORK_SINGLE_INPUT\n"))
      continue;
    for (auto id : {job.selfTest, job.reachTest})
      if (id) witnessProbes.push_back({*id, &job});
  }
  std::vector<std::string> originals;
  for (auto [id, job] : witnessProbes) {
    originals.push_back(std::move(programs[id]));
    programs[id] = withDefines("#define PORK_SINGLE_INPUT 1\n", originals.back());
  }
  // Resolve shared tool versions before cache keys are requested under root clocks.
  if (!mainClocks.empty()) (void)prover.configuration();
  // A slow reachability query must not consume the whole race before
  // Hunt and the safety check have run. Keep domain and witness retries
  // together. Induction retries below already replace companion checks.
  auto initial = run;
  std::vector<const Job*> deferred;
  if (safetyFirst && !run.empty()) {
    for (const auto& job : work) {
      if (!job.reachTest || !run[job.proof] || job.domainTest ||
          job.parts.front()->entry.contains("#ifdef PORK_SINGLE_INPUT\n")) continue;
      initial[*job.reachTest] = false;
      deferred.push_back(&job);
    }
  }
  // --verdicts-out: each function's safety proof as it finishes.
  std::map<std::size_t, const FunctionFacts*> rootOf;
  for (const auto& job : work) rootOf.emplace(job.proof, job.root);
  ProofDone finished;
  if (proofDone) finished = [&](std::size_t i, const ProofResult& answer) {
    auto it = rootOf.find(i);
    if (it == rootOf.end()) return;
    // SLV-43: failures that are only throws a handler of this function
    // catches are no error of it; the verdict is "not supported yet", so
    // the event has no answer. The result itself is unchanged.
    if (answer && !answer->empty()) {
      const auto caught = caughtThrow(*it->second, *answer);
      if (caught.size() == answer->size()) {
        ProverError none;
        none.message = caughtThrowReason(caught);
        proofDone(*it->second, std::unexpected(std::move(none)));
        return;
      }
    }
    proofDone(*it->second, answer);
  };
  results = proveAll(programs, prover, jobs, mainClocks, initial, progress, finished);
  for (const auto* job : deferred) {
    auto& safety = results[job->proof];
    if (!safety || !safety->empty()) continue;
    auto id = *job->reachTest;
    auto reach = proveAll({programs[id]}, prover, 1, {job->clock});
    results[id] = std::move(reach.front());
  }
  std::vector<std::string> fallback;
  std::vector<ProofBudget*> fallbackClocks;
  std::vector<std::size_t> retryIds;
  for (std::size_t i = 0; i < witnessProbes.size(); ++i) {
    auto [id, job] = witnessProbes[i];
    programs[id] = std::move(originals[i]);
    const auto& answer = results[id];
    if (job->selfTest == id && hasWitness(answer)) continue;
    if (job->reachTest == id && answer) {
      std::set<std::string> remaining;
      auto expect = [&](const CFunction& c) {
        for (std::size_t k = 0; k < c.reach.size(); ++k)
          remaining.insert(std::string(kReachMarker) + " " + c.name + " " + std::to_string(k));
      };
      expect(*job->parts.front());
      for (const auto& in : job->inlined) expect(*in.first);
      bool clean = !remaining.empty();
      for (const auto& f : *answer)
        if (!f.missingFunction.empty() || !remaining.erase(f.description)) clean = false;
      if (clean && remaining.empty()) continue;
    }
    retryIds.push_back(id);
    fallback.push_back(programs[id]);
    if (budgetSeconds) fallbackClocks.push_back(job->clock);
  }
  if (!fallback.empty()) {
    auto full = proveAll(fallback, prover, jobs, fallbackClocks);
    for (std::size_t i = 0; i < full.size(); ++i) results[retryIds[i]] = std::move(full[i]);
  }
  // SLV-125: a proof by induction that fails is made again with the loops
  // unrolled (PORK_UNROLL), as without SLV-125: after an induction loop only
  // the last round's postcondition is known. A finding may depend on an
  // unreachable state. Always report the unrolled result, including a
  // model bound or timeout, so that only confirmed findings survive.
  //
  // An induction loop in a called function makes that function's result
  // depend on the round the proof jumps to, not only on its inputs: a type
  // invariant assumed on entry and checked on exit may then take different
  // rounds, a finding no real run has. So when a called function has
  // induction loops, the proof is first made with those unrolled and the
  // root's kept (PORK_CALLEES_UNROLLED with PORK_ROOT_<root>). Its findings
  // replace the first proof's: only the root's induction is left in them.
  // It is the verdict when it holds, or when the root has no loops of its
  // own (then it is the unrolled program); otherwise the unrolled program
  // follows as above.
  {
    auto failed = [&](const ProofResult& r) { return !r || !r->empty(); };
    auto inlined = [](const Job& job, const CFunction* c) { return !job.asContract.contains(c); };
    auto calleeInduction = [&](const Job& job) {
      return std::ranges::any_of(job.parts, [&](const CFunction* c) {
        return c != job.parts.front() && inlined(job, c) && c->unrolledInCallers;
      });
    };
    auto pending = [&](const Job& job) {
      if (!run.empty() && !run[job.proof]) return false;
      bool selfFailed = job.selfTest && !results[*job.selfTest];
      return !selfFailed && failed(results[job.proof]);
    };
    // Replace the proof and its companion checks together.
    auto retry = [&](auto defines, auto select, bool Job::*mode) {
      std::vector<std::vector<std::size_t>> again;
      std::vector<std::string> variant;
      std::vector<ProofBudget*> variantClocks;
      for (Job& job : work) {
        if (!pending(job) || !select(job)) continue;
        std::vector<std::size_t> ids{job.proof};
        if (job.reachTest) ids.push_back(*job.reachTest);
        for (const Lsp& l : job.lsp) ids.push_back(l.proof);
        if (job.orderProof) ids.push_back(*job.orderProof);
        for (std::size_t id : ids) variant.push_back(withDefines(defines(job), programs[id]));
        again.push_back(std::move(ids));
        if (budgetSeconds) variantClocks.resize(variant.size(), job.clock);
        job.*mode = true;
      }
      auto second = proveAll(variant, prover, jobs, variantClocks);
      std::size_t at = 0;
      for (const auto& ids : again) {
        for (std::size_t k = 0; k < ids.size(); ++k) {
          results[ids[k]] = std::move(second[at + k]);
          programs[ids[k]] = std::move(variant[at + k]);
        }
        at += ids.size();
      }
    };
    retry(
        [](const Job& job) {
          return "#define PORK_CALLEES_UNROLLED 1\n#define " + rootMacro(job.parts.front()->name) + " 1\n";
        },
        calleeInduction, &Job::calleesUnrolled);
    retry(
        [](const Job&) { return std::string("#define PORK_UNROLL 1\n"); },
        [&](const Job& job) {
          // Without loops of its own the root's proof above was the unrolled one.
          if (job.calleesUnrolled && !job.parts.front()->unrolled) return false;
          return std::ranges::any_of(job.parts, [&](const CFunction* c) {
            return c->unrolled && inlined(job, c) && (c == job.parts.front() || c->unrolledInCallers);
          });
        },
        &Job::unrolled);
  }
  // A resource limit on the final, concrete proof is the only reason
  // to narrow the root inputs. Never replace a finding or an execution
  // error. The domain witness is independent of the body and its POST.
  std::vector<bool> checkDomain(domainTests.size(), false);
  for (const auto& job : work)
    if (job.domainTest && (run.empty() || run[job.proof])) {
      const auto& answer = results[job.proof];
      checkDomain[*job.domainTest] = answer ? answer->empty() : hitLimit(answer.error());
    }
  witnesses = proveAll(domainTests, prover, jobs, domainClocks, checkDomain);
  // The domain harness assumes every precondition before the extra bound.
  // Its marker therefore also witnesses the ordinary preconditions, but
  // only in the same model. Keep definitive answers and tool failures.
  for (const auto& job : work)
    if (job.selfTest && job.domainTest && checkDomain[*job.domainTest])
      recoverSelfTest(results[*job.selfTest], witnesses[*job.domainTest]);
  {
    std::vector<Job*> pending;
    std::vector<bool> selected;
    std::vector<std::string> restricted;
    std::vector<ProofBudget*> restrictedClocks;
    for (auto& job : work) {
      if (!job.domainTest || !witnessed(job)) continue;
      const auto& answer = results[job.proof];
      if (answer || answer.error().notRun || !hitLimit(answer.error())) continue;
      pending.push_back(&job);
      selected.push_back(run.empty() || run[job.proof]);
      restricted.push_back(withDefines(kApplyProofBound, programs[job.proof]));
      if (budgetSeconds) restrictedClocks.push_back(job.clock);
    }
    auto retries = proveAll(restricted, prover, jobs, restrictedClocks, selected);
    for (std::size_t i = 0; i < pending.size(); ++i) {
      auto& job = *pending[i];
      describeBoundRetry(retries[i], job.parts.front()->proofDomain);
      if (retries[i] && retries[i]->empty()) job.verdict->provedFor = job.parts.front()->proofDomain;
      // Keep the full program for independent attempts in larger models.
      results[job.proof] = std::move(retries[i]);
    }
  }
}

std::set<std::size_t> SilverRun::reachedIn(const ProofResult& r, const CFunction& c) {
  const std::string pre = std::string(kReachMarker) + " " + c.name + " ";
  std::set<std::size_t> got;
  for (const ProofFailure& f : *r)
    if (f.description.starts_with(pre)) got.insert(std::stoul(f.description.substr(pre.size())));
  return got;
}

bool SilverRun::boundedInputs(const Job& job) {
  return job.parts.front()->harnessBounded ||
         std::ranges::any_of(job.parts, [&](const CFunction* c) {
           return c->bodyBounded || (c != job.parts.front() && job.asContract.contains(c) && c->harnessBounded);
         });
}

unsigned SilverRun::boundOf(const Job& job) {
  unsigned bound = 0;
  if (boundedInputs(job))
    for (const CFunction* c : job.parts) bound = std::max(bound, c->sizeBound);
  return bound;
}

std::set<std::size_t> SilverRun::evaluateVerdicts() {
  // Count each selected root once, independently of cache hits, inlining,
  // reachability checks and retries with a larger input model.
  for (const Job& job : work) {
    if (!run.empty() && !run[job.proof]) continue;
    auto& v = *job.verdict;
    const auto& forms = job.parts.front()->inductionForms;
    v.loopsSeen = static_cast<unsigned>(forms.size());
    v.loopsMatched = static_cast<unsigned>(std::ranges::count_if(forms, [](const auto& f) { return f.second; }));
    v.retriedUnrolled = job.unrolled;
  }
  // Stone-domens antaganden före beviset.
  // Tas Silver-domen tillbaka gäller de igen, utan modellens gränser.
  std::map<const Verdict*, Assumptions> stoneAssumed;
  for (const Job& job : work) stoneAssumed.emplace(job.verdict, job.verdict->assumptions);

  // SLV-52, SLV-70: a statement in a called function X that the caller's
  // bounded proof does not reach may be dead code one level up (a branch on a
  // constant never calls X). It is excused only when every function in the
  // proof that calls X directly has a proof of its own that covers every
  // input (proved, no bound in the model or its inputs) and does not reach
  // the statement either: then no input reaches it through any of them. When
  // the root calls X itself, its inputs are bounded and nothing is excused.
  std::map<const CFunction*, const FunctionFacts*> factsOf;
  for (const auto& [usr, g] : facts)
    if (g.c && *g.c) factsOf.emplace(&**g.c, &g);
  std::map<std::string, std::size_t> jobOfUsr;
  for (std::size_t j = 0; j < work.size(); ++j) jobOfUsr.emplace(work[j].root->usr, j);
  // Retry unanswered reachability queries with short concrete traces.
  // Never replace a safety proof or infer dead code from this subset.
  {
    std::vector<std::string> shortRuns;
    std::vector<ProofBudget*> shortRunsClocks;
    std::vector<const Job*> pending;
    for (const Job& job : work) {
      if (!job.reachTest || (!run.empty() && !run[job.proof]) || results[*job.reachTest] ||
          !results[*job.reachTest].error().timedOut || !job.parts.front()->sliceB ||
          !results[job.proof] || !results[job.proof]->empty()) continue;
      const auto& source = programs[*job.reachTest];
      if (!source.contains("defined(PORK_SHORT_REACH)")) continue;
      pending.push_back(&job);
      shortRuns.push_back(withDefines("#define PORK_SHORT_REACH 1\n", source));
      if (budgetSeconds) shortRunsClocks.push_back(job.clock);
    }
    if (!pending.empty()) {
      auto answers = proveAll(shortRuns, prover, jobs, shortRunsClocks);
      for (std::size_t i = 0; i < answers.size(); ++i) {
        const auto& job = *pending[i];
        auto& answer = answers[i];
        auto all = [&](const CFunction& c) {
          auto got = reachedIn(answer, c);
          for (std::size_t k = 0; k < c.reach.size(); ++k)
            if (!got.contains(k)) return false;
          return true;
        };
        if (answer && all(*job.parts.front()) &&
            std::ranges::all_of(job.inlined, [&](const auto& in) { return all(*in.first); }))
          results[*job.reachTest] = std::move(answer);
      }
    }
  }
  auto coversEveryInput = [&](const Job& q) {
    const ProofResult& proof = results[q.proof];
    if (!q.verdict->provedFor.empty() || !proof || !proof->empty() || !q.reachTest || !results[*q.reachTest]) return false;
    return !q.parts.front()->harnessBounded &&
           std::ranges::none_of(q.parts, [](const CFunction* c) { return c->bounded || c->bodyBounded; });
  };
  auto deadAbove = [&](const Job& job, const CFunction& x, std::size_t k) {
    auto xf = factsOf.find(&x);
    if (xf == factsOf.end()) return false;
    bool anyCaller = false;
    for (const CFunction* p : job.parts) {
      if (job.asContract.contains(p)) continue;
      auto pf = factsOf.find(p);
      if (pf == factsOf.end()) return false;
      if (!pf->second->callees.contains(xf->second->usr) && !p->contractCallees.contains(xf->second->usr) &&
          !p->devirtualized.contains(xf->second->usr))
        continue;
      if (p == job.parts.front()) return false;
      auto j = jobOfUsr.find(pf->second->usr);
      if (j == jobOfUsr.end()) return false;
      const Job& q = work[j->second];
      if (!coversEveryInput(q)) return false;
      if (std::ranges::none_of(q.inlined, [&](const auto& in) { return in.first == &x; })) return false;
      if (reachedIn(results[*q.reachTest], x).contains(k)) return false;
      anyCaller = true;
    }
    return anyCaller;
  };

  // SLV-130: a proof that holds in model A but has a line (of the root or
  // of a function whose body is in the proof) that its bounded inputs never
  // reach, when model B could take it: model B decides below.
  std::set<std::size_t> unreachedInA;
  // SLV-52: jobs with an unreached statement of the root under a bounded
  // model, and those with one in a called function (the function, the
  // statement, its line and the name shown).
  std::map<std::size_t, std::set<std::size_t>> unreachedRoot;
  struct UnreachedCallee {
    const CFunction* callee;
    std::size_t statement;
    unsigned line;
    std::string name;
  };
  std::map<std::size_t, UnreachedCallee> unreachedCallee;
  // SLV-52: jobs whose only unreached statements are in lambdas with a
  // harness of their own, and those statements.
  std::map<std::size_t, std::set<std::size_t>> lambdaUnreached;
  // SLV-130: preconditions that cannot hold in model A, when model B could
  // take the function: model B runs the self-test too, and decides below.
  std::set<std::size_t> unsatisfiableInA;
  auto fitsModelB = [&](const Job& job) {
    return std::ranges::all_of(job.parts, [](const CFunction* c) { return c->vectorB && !c->boundedB; });
  };
  // the proof leans on the model's bound as SLV-70 sees it (the root's
  // inputs, or a bounded type or arbitrary state in any part): the bound, or 0.
  // A bounded type alone (a std::vector built in the body) is no bound on
  // the inputs: the model reports a container that would grow beyond it.
  // The proof leans on the bound when the root's inputs or arbitrary state
  // in any part are bounded, or when it takes a called function by its
  // contract and that function's own proof is bounded (SLV-18: the caller
  // is then silver only up to the bound too).
  auto addAssumptions = [&](const Job& job, Verdict& v) {
    for (const CFunction* c : job.parts) {
      v.assumptions.insert(c->assumptions.begin(), c->assumptions.end());
      if (job.unrolled || (job.calleesUnrolled && c != job.parts.front()))
        v.assumptions.insert(c->unrolledAssumptions.begin(), c->unrolledAssumptions.end());
      // SLV-127: a called function's search loops are unrolled.
      if (job.unrolled || c != job.parts.front())
        v.assumptions.insert(c->searchAssumptions.begin(), c->searchAssumptions.end());
    }
    // SLV-128: a size assumption the root names by its parameters
    // (`std::span size <= 16 for 'src'`) stands for the same one without
    // names that a called function brings.
    std::erase_if(v.assumptions, [&](const Assumption& a) {
      auto named = v.assumptions.lower_bound(a.text + " for '");
      return named != v.assumptions.end() && named->text.starts_with(a.text + " for '");
    });
  };
  for (std::size_t i = 0; i < work.size(); ++i) {
    Verdict& v = *work[i].verdict;
    if (work[i].selfTest) {
      const ProofResult& sat = results[*work[i].selfTest];
      if (!sat) {
        v.reason = failedText(sat.error(), " (precondition self-test)");
        v.limitHit = hitLimit(sat.error());
        noteStop(v, sat.error(), "self-test", v.reason);
        continue;
      }
      if (std::ranges::none_of(*sat, [](const ProofFailure& f) { return f.description == kSatisfiableMarker; })) {
        unsigned bound = boundOf(work[i]);
        v.reason = noWitnessReason(*sat, bound);
        if (bound > 0 && work[i].lsp.empty() && fitsModelB(work[i])) unsatisfiableInA.insert(i);
        continue;
      }
    }
    const ProofResult& failures = results[work[i].proof];
    if (work[i].domainTest && !witnessed(work[i]) && (failures ? failures->empty() : hitLimit(failures.error()))) {
      const auto& sat = witnesses[*work[i].domainTest];
      if (!sat) {
        v.reason = failedText(sat.error(), " (PORK_PROVED_FOR self-test)");
        v.limitHit = hitLimit(sat.error());
        noteStop(v, sat.error(), "self-test", v.reason);
      } else if (sat->empty()) {
        v.reason = "PORK_PROVED_FOR has no witness under the preconditions";
        if (boundOf(work[i]) && work[i].lsp.empty() && fitsModelB(work[i])) unreachedInA.insert(i);
      } else {
        v.reason = "invalid PORK_PROVED_FOR expression";
      }
      continue;
    }
    // Bevisaren svarade på annat sätt än vanligt (lösaren kraschade).
    std::string note = prover.noteFor(programs[work[i].proof]);
    if (!failures) {
      v.reason = failedText(failures.error());
      v.limitHit = hitLimit(failures.error());
      noteStop(v, failures.error(), "proof", v.reason);
      v.safetyTimedOut = failures.error().timedOut && !failures.error().notRun &&
                         (run.empty() || run[work[i].proof]);
      if (v.safetyTimedOut && v.loopsSeen == v.loopsMatched) {
        for (const auto* body : work[i].parts) {
          if (body == work[i].parts.front() || work[i].asContract.contains(body)) continue;
          if (std::ranges::any_of(body->inductionForms, [](const auto& f) { return !f.second; })) {
            v.unmatchedCallee = factsOf.at(body)->name;
            break;
          }
        }
      }
      // SLV-16, SLV-89: a loop or a recursion that runs as often as the
      // inputs say is unrolled to --unwind; a precondition that bounds the
      // inputs makes the proof smaller, more time seldom does.
      if (v.limitHit && !failures.error().notRun) {
        std::vector<std::string> open = locatedHintsOf(work[i].parts, work[i].asContract, factsOf);
        auto listed = [](const std::vector<std::string>& all) {
          std::string named;
          std::size_t k = 0;
          for (const std::string& o : all) {
            if (k == 2) break;
            named += (k++ == 0 ? "" : all.size() == 2 ? " and " : ", ") + o;
          }
          if (all.size() > 2) named += " and " + std::to_string(all.size() - 2) + " more";
          return named;
        };
        // SLV-192: without such a loop, a product of two values that the
        // inputs choose is the likely cost; the advice on time stays, since
        // the product need not be the reason.
        if (open.empty() && failures.error().timedOut) {
          std::vector<std::string> products =
              locatedHintsOf(work[i].parts, work[i].asContract, factsOf, &CFunction::openProducts);
          if (!products.empty())
            v.reason += "; " + listed(products) + (products.size() == 1 ? " multiplies" : " multiply") +
                        " two values that the inputs choose: a precondition that bounds one of them makes the "
                        "proof smaller (SLV-192)";
        }
        if (failures.error().timedOut) {
          auto arithmetic = locatedHintsOf(work[i].parts, work[i].asContract, factsOf,
                                           &CFunction::openFloatOperations);
          if (!arithmetic.empty())
            v.reason += "; possible proof cost from " + listed(arithmetic) +
                        ". Moving the arithmetic to a helper with a contract can make the caller's proof "
                        "smaller (SLV-192)";
        }
        if (v.safetyTimedOut) {
          auto costs = locatedHintsOf(work[i].parts, work[i].asContract, factsOf, &CFunction::modelCosts);
          if (!costs.empty())
            v.reason += "; possible model cost from " + listed(costs) +
                        ". Splitting the code alone may leave the same work in the proof (SLV-192)";
        }
        if (!open.empty()) {
          std::string named = listed(open);
          // more time is not the advice here
          if (auto at = v.reason.find(" (raise --silver-timeout)"); at != std::string::npos)
            v.reason.erase(at, std::string_view(" (raise --silver-timeout)").size());
          v.reason += "; " + named + (open.size() == 1 ? " runs" : " run") +
                      " as often as the inputs say: a precondition that bounds them makes the proof smaller (SLV-16)";
        }
      }
      if (v.safetyTimedOut && v.loopsSeen && v.loopsMatched == 0 && work[i].parts.front()->loopGeneratorSkipped)
        v.reason += "; no loop generator was tried for this function";
    } else if (failures->empty()) {
      v.kind = Verdict::Kind::silver;
      v.proverNote = note;
      v.sizeBound = boundOf(work[i]);
      v.proofRounds = prover.proofRounds(programs[work[i].proof]);
      addAssumptions(work[i], v);
      // SLV-70: with no input of a bounded size the size bounds of the types
      // are not assumptions of the proof.
      if (!boundedInputs(work[i]))
        std::erase_if(v.assumptions, [](const Assumption& a) { return a.kind == AssumptionKind::bound; });
    }
    else if (const auto caught = caughtThrow(*work[i].root, *failures); caught.size() == failures->size()) {
      // SLV-43: only throws that a handler here catches. The path after
      // the handler is not translated, so it is not Silver, and no error.
      v.reason = caughtThrowReason(caught);
    } else {
      // Such a throw is no finding; the other failures are.
      std::vector<ProofFailure> errors = uncaughtFailures(*work[i].root, *failures);
      v.reason = reasonFor(errors, work[i].contracts);
      v.findings = findingsFor(errors, work[i].contracts);
      v.findingParts = findingPartsFor(errors, work[i].contracts);
      if (!note.empty()) v.reason += " (" + note + ")";
      v.modelInputs = reportedFailure(errors).modelInputs;
    }
    if (v.kind != Verdict::Kind::silver) continue;
    // Varje sats ska nås inom modellens gränser; annars är beviset tomt
    // för den delen (en gren som bara nås med fler än --vector-bound element).
    if (work[i].reachTest) {
      const CFunction& root = *work[i].parts.front();
      const ProofResult& r = results[*work[i].reachTest];
      std::string why;
      if (!r) {
        why = failedText(r.error(), " (reachability self-test)");
        v.limitHit = hitLimit(r.error());
        noteStop(v, r.error(), "reachability", why);
      } else {
        std::set<std::size_t> hit;
        const std::string prefix = std::string(kReachMarker) + " " + root.name + " ";
        for (const ProofFailure& f : *r)
          if (f.description.starts_with(prefix)) hit.insert(std::stoul(f.description.substr(prefix.size())));
        // SLV-70: utan gränser i modellen (ingen del har en storlek <= --vector-bound;
        // loopar fäller beviset via unwinding assertions) täcker beviset alla indata
        // som förvillkoren tillåter, så en sats som aldrig nås är död. Kan ingen av
        // de döda satserna ge ett körtidsfel blir det en varning, inte not silver.
        bool bounded = std::ranges::any_of(work[i].parts, [](const CFunction* c) { return c->bounded; });
        std::optional<unsigned> line;
        std::vector<ReachPoint> dead;
        std::set<std::size_t> deadIds;
        bool allHarmless = true;
        // A statement of a template or a generic lambda has a marker in each
        // instantiation, at one place in the source. Each must be reached; the
        // line named is one that no instantiation reaches when there is one
        // (std::visit: the branch of the alternative the variant never holds),
        // not a line another instantiation runs.
        std::set<std::pair<unsigned, unsigned>> reachedAt;
        for (std::size_t k : hit)
          if (k < root.reach.size()) reachedAt.emplace(root.reach[k].line, root.reach[k].column);
        // SLV-52: without bounds, a std::visit instance none of whose
        // statements the proof reaches is one for an alternative the variant
        // never holds, for any input: it is not required.
        std::set<std::size_t> deadArms;
        if (!bounded)
          for (const std::set<std::size_t>& arm : root.dispatchArms)
            if (std::ranges::none_of(arm, [&](std::size_t k) { return hit.contains(k); }))
              deadArms.insert(arm.begin(), arm.end());
        std::optional<unsigned> sharedLine;
        for (std::size_t k = 0; k < root.reach.size(); ++k) {
          if (hit.contains(k) || deadArms.contains(k)) continue;
          dead.push_back(root.reach[k]);
          deadIds.insert(k);
          allHarmless = allHarmless && root.reach[k].harmless;
          std::optional<unsigned>& at =
              reachedAt.contains({root.reach[k].line, root.reach[k].column}) ? sharedLine : line;
          if (!at || root.reach[k].line < *at) at = root.reach[k].line;
        }
        bool inOneInstance = !line && sharedLine;
        if (!line) line = sharedLine;
        if (line && !bounded && allHarmless) {
          v.deadCode = std::move(dead);
          line.reset();
        }
        if (line) {
          why = "line " + std::to_string(*line) +
                " is never reached in the proof: it needs more than the model's bounds (--vector-bound, --unwind) "
                "or is dead code" +
                (inOneInstance ? " (in one instantiation of its template or generic lambda)" : "");
          if (bounded) unreachedRoot.emplace(i, deadIds);
          if (v.sizeBound > 0 && work[i].lsp.empty() && fitsModelB(work[i])) unreachedInA.insert(i);
          // SLV-52: only statements of lambdas that a harness of their own
          // can prove for every argument (lambdaEntry): tried below.
          if (!root.lambdaEntry.empty() && std::ranges::all_of(deadIds, [&](std::size_t k) {
                return root.lambdaReach.contains(k);
              }))
            lambdaUnreached.emplace(i, deadIds);
        }
        // En sats i en anropad funktion som beviset inte når. Utan
        // gränser i modellen täcker beviset alla indata, så den nås aldrig
        // från den här funktionen; med gränser kan den nås vid körning.
        bool inputsBounded = root.harnessBounded ||
                             std::ranges::any_of(work[i].parts, [](const CFunction* c) { return c->bodyBounded; });
        if (why.empty() && inputsBounded)
          for (const auto& [c, cname] : work[i].inlined) {
            std::set<std::size_t> got = reachedIn(r, *c);
            std::optional<unsigned> at;
            for (std::size_t k = 0; k < c->reach.size(); ++k)
              if (!got.contains(k) && !deadAbove(work[i], *c, k) && (!at || c->reach[k].line < *at))
                at = c->reach[k].line;
            if (!at) continue;
            for (std::size_t k = 0; k < c->reach.size(); ++k)
              if (!got.contains(k) && c->reach[k].line == *at && !deadAbove(work[i], *c, k)) {
                unreachedCallee.emplace(i, UnreachedCallee{c, k, *at, cname});
                break;
              }
            why = "line " + std::to_string(*at) + " of '" + cname + "' is never reached in the proof of this caller: " +
                  "it needs more than the model's bounds (--vector-bound, --unwind)";
            if (v.sizeBound > 0 && work[i].lsp.empty() && fitsModelB(work[i])) unreachedInA.insert(i);
            break;
          }
      }
      if (!why.empty()) {
        v.kind = Verdict::Kind::stone;
        v.reason = why;
        continue;
      }
    }
    for (const Lsp& l : work[i].lsp) {
      const ProofResult& r = results[l.proof];
      std::string why;
      if (!r) {
        why = failedText(r.error());
        v.limitHit = hitLimit(r.error());
      } else if (!r->empty()) {
        // SLV-43: a caught callee throw is no error of the override. Only
        // such throws is inconclusive: it keeps the method's own finding,
        // and still keeps a clean method from Silver.
        const auto errors = uncaughtFailures(*work[i].root, *r);
        if (errors.empty() && v.kind != Verdict::Kind::silver) continue;
        why = errors.empty() ? caughtThrowReason(caughtThrow(*work[i].root, *r)) : reasonFor(errors, work[i].contracts);
      }
      if (why.empty()) continue;
      v.kind = Verdict::Kind::stone;
      v.reason = !r && r.error().notRun ? why : "does not satisfy the contract of '" + l.method + "': " + why;
      break;
    }
  }

  // SLV-52: is it only the bound, or also an invariant of the objects
  // inside the inputs? The reachability program runs once more without
  // those invariants. A statement reached there is one that, within the
  // bound, only inputs that break an invariant reach: the reason says so.
  // More elements may still reach it, so the advice on the bound and the
  // verdict stay.
  {
    std::vector<std::string> freed;
    std::vector<ProofBudget*> freedClocks;
    std::vector<std::size_t> who;
    for (const auto& [i, ids] : unreachedRoot) {
      const CFunction& root = *work[i].parts.front();
      const std::string& source = programs[*work[i].reachTest];
      if (root.insideInvariants.empty() || !source.contains("#ifndef PORK_FREE_INSIDE")) continue;
      freed.push_back(withDefines("#define PORK_FREE_INSIDE 1\n", source));
      who.push_back(i);
      if (budgetSeconds) freedClocks.push_back(work[i].clock);
    }
    // the statements an invariant inside rules out, and the invariants
    std::map<std::pair<const CFunction*, std::size_t>, std::string> ruledOut;
    auto answers = proveAll(freed, prover, jobs, freedClocks);
    for (std::size_t n = 0; n < who.size(); ++n) {
      if (!answers[n]) continue;
      const Job& job = work[who[n]];
      const CFunction& root = *job.parts.front();
      std::set<std::size_t> got = reachedIn(answers[n], root);
      const std::set<std::size_t>& ids = unreachedRoot.at(who[n]);
      if (!std::ranges::all_of(ids, [&](std::size_t k) { return got.contains(k); })) continue;
      // all were left out together: which of them it is, is not known
      std::string which;
      for (const std::string& inv : root.insideInvariants) which += (which.empty() ? "" : " or ") + inv;
      for (std::size_t k : ids) ruledOut.emplace(std::pair{&root, k}, which);
      Verdict& v = *job.verdict;
      if (std::size_t at = v.reason.find(" is never reached in the proof: "); at != std::string::npos)
        v.reason = v.reason.substr(0, at) + " is never reached in the proof: within the model's bounds only inputs "
                   "that break " + which + " reach it; if the check only repeats an invariant it can be removed, "
                   "otherwise more elements (--vector-bound) may reach it (SLV-52)";
    }
    for (const auto& [i, u] : unreachedCallee) {
      auto it = ruledOut.find({u.callee, u.statement});
      if (it == ruledOut.end()) continue;
      work[i].verdict->reason = "line " + std::to_string(u.line) + " of '" + u.name +
                                "' is never reached in the proof of this caller: within the model's bounds only "
                                "inputs that break " + it->second + " reach it in '" + u.name +
                                "' itself; see the reason there (SLV-52)";
    }
  }

  // SLV-130: a bounded proof whose functions all fit model B is proved again
  // with PORK_VECTOR_B, where a std::vector of model B has any size, when
  // nothing else in the model is bounded. Proved there, the size assumption
  // says so and the bound goes. A run-time error found there is an error, as in
  // the second proof below; a finding of the model (a loop bound, an
  // operation of model A) or no answer leaves the verdict as it is.
  // So is a proof with a line the bounded inputs never reach (a branch on
  // size() >= 64): there model B also runs the reachability program, and
  // the verdict is silver only if every statement is reached. And so are
  // preconditions that cannot hold in model A (s.size() >= 54): model B runs
  // the self-test first; they cannot hold there either, they contradict
  // each other; they can, model B decides as for an unreached line.
  std::set<std::size_t> unboundedByB;
  // HLP-FAST-BREAK-1: the translation's notes, whatever the verdict.
  for (const Job& job : work) job.verdict->notes = job.parts.front()->notes;

  // SLV-130: model A's silver verdict of a proof that model B took the
  // bound from. Model B assumes the contracts of the functions the proof
  // relies on; one that is itself silver only up to N elements gives the
  // bound back below (the fixpoint).
  std::map<const Verdict*, SilverInA> silverInA;
  {
    struct ProgramsB {
      std::size_t job;
      std::size_t proof;
      std::optional<std::size_t> reach;
      std::optional<std::size_t> self;
      std::optional<std::size_t> domain{};
    };
    std::vector<ProgramsB> jobB;
    std::vector<std::string> programsB;
    std::vector<ProofBudget*> programsBClocks;
    for (std::size_t i = 0; i < work.size(); ++i) {
      bool unsat = unsatisfiableInA.contains(i);
      bool unreached = unsat || unreachedInA.contains(i);
      if (!unreached && (work[i].verdict->kind != Verdict::Kind::silver || work[i].verdict->sizeBound == 0)) continue;
      if (!run.empty() && !run[work[i].proof]) continue;
      // Another bound (a string, a map, a span) stays in model B, and its
      // arrays have no loop limit there: model B is only for proofs whose
      // one bound is the size of a std::vector of model B.
      if (!fitsModelB(work[i])) continue;
      ProgramsB b{i, programsB.size(), std::nullopt, std::nullopt};
      programsB.push_back("#define PORK_VECTOR_B\n" + programs[work[i].proof]);
      if (unreached && work[i].reachTest) {
        b.reach = programsB.size();
        programsB.push_back(withDefines("#define PORK_VECTOR_B\n", programs[*work[i].reachTest]));
      }
      if (unsat) {
        b.self = programsB.size();
        programsB.push_back("#define PORK_VECTOR_B\n" + programs[*work[i].selfTest]);
      }
      if (work[i].domainTest) {
        b.domain = programsB.size();
        programsB.push_back("#define PORK_VECTOR_B\n" + domainTests[*work[i].domainTest]);
      }
      jobB.push_back(b);
      if (budgetSeconds) programsBClocks.resize(programsB.size(), work[i].clock);
    }
    // A slice abstracts state, so it may prove safety but cannot supply
    // concrete findings or witnesses. Leave self-tests and reach untouched.
    std::vector<std::string> slices;
    std::vector<ProofBudget*> slicesClocks;
    std::vector<std::size_t> ids;
    for (const auto& b : jobB) {
      const auto* root = work[b.job].parts.front();
      if (!root->sliceB) continue;
      ids.push_back(b.proof);
      if (budgetSeconds) slicesClocks.push_back(work[b.job].clock);
      slices.push_back("#define PORK_VECTOR_B\n#define PORK_SLICE_" + root->name + " 1\n" +
                       programs[work[b.job].proof]);
    }
    auto attempts = proveAll(slices, prover, jobs, slicesClocks);
    std::vector<bool> concrete(programsB.size(), true);
    for (std::size_t i = 0; i < ids.size(); ++i)
      if (attempts[i] && attempts[i]->empty()) concrete[ids[i]] = false;
    auto proved = proveAll(programsB, prover, jobs, programsBClocks, concrete);
    for (std::size_t i = 0; i < ids.size(); ++i)
      if (!concrete[ids[i]]) proved[ids[i]] = std::move(attempts[i]);
    for (const ProgramsB& b : jobB) {
      Job& job = work[b.job];
      Verdict& v = *job.verdict;
      if (b.self) {
        if (b.domain) recoverSelfTest(proved[*b.self], proved[*b.domain]);
        const ProofResult& sat = proved[*b.self];
        if (!sat) continue;
        if (std::ranges::none_of(*sat, [](const ProofFailure& f) { return f.description == kSatisfiableMarker; })) {
          v.reason = noWitnessReason(*sat, 0);
          continue;
        }
      }
      auto& provedB = proved[b.proof];
      bool restrictedB = false;
      if (b.domain && !provedB && hitLimit(provedB.error()) && !provedB.error().notRun &&
          hasWitness(proved[*b.domain])) {
        ProofBudget::Scope scope(job.clock);
        provedB = prover.prove(withDefines(kApplyProofBound, programsB[b.proof]));
        restrictedB = true;
        if (!provedB && !provedB.error().notRun) {
          describeBoundRetry(provedB, job.parts.front()->proofDomain);
          if (v.kind == Verdict::Kind::silver) {
            v.notes.push_back({job.root->line, job.root->column,
                               "Proof for all sizes failed. " + provedB.error().message});
          } else {
            v.reason = failedText(provedB.error());
            v.limitHit = hitLimit(provedB.error());
            noteStop(v, provedB.error(), "proof", v.reason);
            v.safetyTimedOut = provedB.error().timedOut;
          }
        }
      }
      if (!provedB) continue;
      std::vector<ProofFailure> errors;
      for (const ProofFailure& f : *provedB)
        if (!f.description.starts_with(kLoopBoundFailure) && f.description.find("(raise --") == std::string::npos &&
            !f.description.starts_with("pork: ") && f.missingFunction.empty())
          errors.push_back(f);
      // SLV-43: a caught callee throw is no error. With only such throws
      // model B proved nothing more, and the verdict of model A stands, as
      // for a finding of the model itself (below).
      errors = uncaughtFailures(*job.root, errors);
      if (!errors.empty()) {
        v.kind = Verdict::Kind::stone;
        // SLV-130: the container that model B let grow, a std::vector, a
        // std::deque or a std::span
        auto bounded = [&](std::string_view prefix) {
          return std::ranges::any_of(job.parts, [&](const CFunction* c) {
            return std::ranges::any_of(c->assumptions, [&](const std::string& a) { return a.starts_with(prefix); });
          });
        };
        v.reason = reasonFor(errors, job.contracts) +
                   (bounded("std::vector size <= ")  ? " (with a std::vector of any size)"
                    : bounded("std::deque size <= ") ? " (with a std::deque of any size)"
                                                     : " (with a std::span of any size)");
        v.findings = findingsFor(errors, job.contracts);
        v.findingParts = findingPartsFor(errors, job.contracts);
        v.modelInputs = reportedFailure(errors).modelInputs;
        continue;
      }
      if (b.domain && !hasWitness(proved[*b.domain])) {
        const auto& sat = proved[*b.domain];
        if (sat) {
          v.kind = Verdict::Kind::stone;
          v.reason = sat->empty() ? "PORK_PROVED_FOR has no witness under the preconditions"
                                  : "invalid PORK_PROVED_FOR expression";
        }
        continue;
      }
      if (!provedB->empty()) continue;
      if (b.reach) {
        // every statement of the root, and of each function whose body is
        // in the proof, is reached in model B; otherwise the reason of
        // model A stands
        const ProofResult& r = proved[*b.reach];
        if (!r) continue;
        auto all = [&](const CFunction& c) { return reachedIn(r, c).size() == c.reach.size(); };
        if (!all(*job.parts.front()) ||
            !std::ranges::all_of(job.inlined, [&](const auto& in) { return all(*in.first); }))
          continue;
      }
      silverInA[&v] = {v.assumptions, v.sizeBound, v.kind == Verdict::Kind::silver, v.provedFor};
      v.provedFor = restrictedB ? job.parts.front()->proofDomain : "";
      if (b.reach || b.self || v.kind != Verdict::Kind::silver) {
        if (b.self || v.kind != Verdict::Kind::silver) addAssumptions(job, v);
        v.kind = Verdict::Kind::silver;
        v.reason.clear();
      }
      Assumptions kept;
      for (const Assumption& a : v.assumptions)
        kept.insert(a.text.starts_with("std::vector size <= ")  ? Assumption("std::vector size <= PTRDIFF_MAX / element size")
                    : a.text.starts_with("std::deque size <= ") ? Assumption("std::deque size <= PTRDIFF_MAX / element size")
                    : a.text.starts_with("std::span size <= ")  ? Assumption("std::span size <= PTRDIFF_MAX / element size")
                                                                 : a);
      v.assumptions = std::move(kept);
      v.sizeBound = 0;
      unboundedByB.insert(b.job);
    }
  }

  // SLV-52: a statement of a lambda that the proof does not reach (a
  // predicate given an empty range) is reached and proved when a harness
  // calls the lambda with arbitrary arguments: it captures nothing and
  // takes scalars, so that proves it for every call the function could
  // make. The harness replaces the function's own; its proof shall find
  // nothing and reach every such statement, else the reason stands.
  {
    struct LambdaPrograms {
      std::size_t job;
      std::size_t proof;
      std::size_t reach;
    };
    std::vector<LambdaPrograms> jobL;
    std::vector<std::string> programsL;
    std::vector<ProofBudget*> programsLClocks;
    for (const auto& [i, ids] : lambdaUnreached) {
      const Job& job = work[i];
      if (job.verdict->kind == Verdict::Kind::silver || !job.reachTest) continue;
      const CFunction& root = *job.parts.front();
      const std::string& proof = programs[job.proof];
      const std::string& reach = programs[*job.reachTest];
      if (!proof.ends_with(root.entry) || !reach.ends_with(root.entry)) continue;
      jobL.push_back({i, programsL.size(), programsL.size() + 1});
      programsL.push_back(proof.substr(0, proof.size() - root.entry.size()) + root.lambdaEntry);
      programsL.push_back(reach.substr(0, reach.size() - root.entry.size()) + root.lambdaEntry);
      if (budgetSeconds) programsLClocks.resize(programsL.size(), job.clock);
    }
    auto proved = proveAll(programsL, prover, jobs, programsLClocks);
    for (const LambdaPrograms& l : jobL) {
      Job& job = work[l.job];
      const ProofResult& pr = proved[l.proof];
      const ProofResult& rr = proved[l.reach];
      if (!pr || !pr->empty() || !rr) continue;
      std::set<std::size_t> got = reachedIn(rr, *job.parts.front());
      if (!std::ranges::includes(got, lambdaUnreached.at(l.job))) continue;
      job.verdict->kind = Verdict::Kind::silver;
      job.verdict->reason.clear();
    }
  }

  // a bounded proof covers inputs up to --vector-bound elements, and an
  // error that needs a few more (a fixed buffer of 20 filled from the input)
  // is not seen. The same program is proved again with twice the bound; a
  // run-time error found there takes the verdict back. Not a guarantee for
  // all sizes: an error above the second bound is still not seen. A finding
  // of the model itself (a loop or growth bound, "raise --...") and a
  // prover that gives no answer leave the verdict as it is.
  // The check can only take a verdict back, so it has a time of its own
  // (the prover's limit per program), not what the function's budget has
  // left: the steps before it may take seconds more on one machine than on
  // another, and a check left without time would hide a fault there that
  // another machine finds (SLV-119).
  {
    std::vector<std::size_t> wideJob;
    std::vector<std::string> widePrograms;
    for (std::size_t i = 0; i < work.size(); ++i) {
      if (work[i].verdict->kind != Verdict::Kind::silver || unboundedByB.contains(i)) continue;
      if (!run.empty() && !run[work[i].proof]) continue;
      const CFunction* withBound = nullptr;
      for (const CFunction* c : work[i].parts)
        if (!c->widePrefix.empty()) withBound = c;
      if (withBound == nullptr) continue;
      wideJob.push_back(i);
      widePrograms.push_back(withBound->widePrefix + programs[work[i].proof]);
    }
    auto wide = proveAll(widePrograms, prover, jobs, {});
    for (std::size_t k = 0; k < wideJob.size(); ++k) {
      Job& job = work[wideJob[k]];
      unsigned bound = 0;
      for (const CFunction* c : job.parts) bound = std::max(bound, c->wideBound);
      Verdict& v = *job.verdict;
      // The verdict stays silver within the bound, but says that the check
      // above it did not happen (no answer) or stopped at a model bound, so
      // the protection is not taken for granted.
      auto noteAbove = [&](const std::string& what) {
        v.proverNote += (v.proverNote.empty() ? "" : "; ") + what + " with inputs of up to " + std::to_string(bound) +
                        " elements, above --vector-bound";
      };
      if (!wide[k]) {
        noteAbove("no answer");
        continue;
      }
      std::vector<ProofFailure> errors;
      bool modelBound = false;
      for (const ProofFailure& f : *wide[k])
        if (!f.description.starts_with(kLoopBoundFailure) && f.description.find("(raise --") == std::string::npos &&
            f.missingFunction.empty())
          errors.push_back(f);
        else
          modelBound = true;
      // SLV-43: a caught callee throw above --vector-bound is not proved
      // there, and is no error: a note, as for a model bound.
      if (auto caught = caughtThrow(*job.root, errors); !errors.empty() && caught.size() == errors.size()) {
        noteAbove("a throw in '" + caught.front() + "' that a handler catches, not handled yet");
        continue;
      }
      errors = uncaughtFailures(*job.root, errors);
      if (errors.empty()) {
        if (modelBound) noteAbove("checked only to a model bound");
        continue;
      }
      v.kind = Verdict::Kind::stone;
      v.reason = reasonFor(errors, job.contracts) + " (with inputs of up to " + std::to_string(bound) +
                 " elements, above --vector-bound)";
      v.findings = findingsFor(errors, job.contracts);
      v.findingParts = findingPartsFor(errors, job.contracts);
      v.modelInputs = reportedFailure(errors).modelInputs;
    }
  }

  // SLV-133: a division that may fail, in a function that divides by its
  // own integer parameters. The proof is tried again with them assumed
  // non-zero on entry, then positive, as PORK_PRE would have it; when it then
  // holds, the reason says so. Only a tip: the verdict stays as it is.
  {
    // The tip holds only if it leaves the proof something to prove: the
    // condition is satisfiable with the preconditions (their self-test, with
    // it assumed too, still finds an input), and the statements on the
    // failing line that the proof reached are still reached.
    // SLV-136 uses the same: a precondition `a + c <= b` that wraps
    // around is tried in the form that does not. SLV-143: the proof is
    // tried with the body of a called function in place of its contract
    // (PORK_POST, PORK_UNCHANGED); when it then holds, the postcondition says too little for
    // this caller. A group is one kind of tip: the first candidate of a
    // group that holds is named.
    struct Tip {
      std::size_t job;
      std::string text;  // the end of the reason
      int group;
      std::size_t proof;
      std::optional<std::size_t> sat, reach;
      unsigned line;
    };
    std::vector<Tip> tips;
    std::vector<std::string> tipPrograms;
    std::vector<ProofBudget*> tipProgramsClocks;
    for (std::size_t i = 0; i < work.size(); ++i) {
      Verdict& v = *work[i].verdict;
      if (v.kind != Verdict::Kind::stone || (!run.empty() && !run[work[i].proof])) continue;
      const ProofResult& failures = results[work[i].proof];
      if (!failures || failures->empty()) continue;
      // SLV-43: the reported failure is among the errors, as in the reason.
      const auto errors = uncaughtFailures(*work[i].root, *failures);
      if (errors.empty()) continue;
      const ProofFailure f = reportedFailure(errors);
      if (!f.missingFunction.empty() || !v.reason.starts_with(f.description)) continue;
      // preconditions whose self-test is not run (only inherited ones):
      // whether the tip contradicts them is not known
      if (!work[i].parts.front()->satisfiable.empty() && !work[i].selfTest) continue;
      if (work[i].reachTest && !results[*work[i].reachTest]) continue;
      auto tryWith = [&](const std::function<std::string(const std::string&)>& make, const std::string& text,
                         int group) {
        Tip t{i, text, group, tipPrograms.size(), std::nullopt, std::nullopt, f.line};
        tipPrograms.push_back(make(programs[work[i].proof]));
        if (work[i].selfTest) {
          t.sat = tipPrograms.size();
          tipPrograms.push_back(make(programs[*work[i].selfTest]));
        }
        if (work[i].reachTest) {
          t.reach = tipPrograms.size();
          tipPrograms.push_back(make(programs[*work[i].reachTest]));
        }
        tips.push_back(std::move(t));
        if (budgetSeconds) tipProgramsClocks.resize(tipPrograms.size(), work[i].clock);
      };
      auto candidate = [&](const std::string& cond, const std::string& text, int group) {
        std::string define = "#define PORK_TRY_PRE (" + cond + ")\n";
        tryWith([&](const std::string& p) { return define + p; }, text, group);
      };
      // SLV-143: each function the proof takes as its contract, one at a
      // time, as its body (the first one that holds is named). Not a body
      // that calls a function of the program that the proof does not have.
      for (const FunctionFacts* g : work[i].relies) {
        const CFunction& gc = **g->c;
        if (gc.definition.empty() || gc.contract.empty()) continue;
        bool whole = true;
        for (const auto& [usr, callee] : g->callees) {
          auto it = facts.find(usr);
          if (it == facts.end() || it->second.trusted || gc.throwOnly.contains(usr)) continue;
          whole = whole && it->second.c && *it->second.c &&
                  std::ranges::find(work[i].parts, &**it->second.c) != work[i].parts.end();
        }
        if (!whole) continue;
        auto once = [&](const std::string& p) {
          std::size_t at = p.find(gc.contract);
          return at != std::string::npos && p.find(gc.contract, at + 1) == std::string::npos;
        };
        if (!once(programs[work[i].proof])) continue;
        tryWith(
            [&gc](const std::string& p) {
              std::string out = p;
              std::size_t at = out.find(gc.contract);
              if (at != std::string::npos) out.replace(at, gc.contract.size(), gc.definition);
              return out;
            },
            " (with the body of '" + g->name + "' in place of its contract the proof holds: its postcondition says too little)",
            2);
      }
      // SLV-136: every wrapping part at once, whatever the finding.
      if (const auto& wraps = work[i].parts.front()->wraps; !wraps.empty()) {
        std::string cond, shown, instead;
        for (const CFunction::WrapBound& w : wraps) {
          cond += (cond.empty() ? "" : " && ") + w.cond;
          shown += (shown.empty() ? "" : " && ") + w.shown;
          instead += (instead.empty() ? "" : " && ") + w.instead;
        }
        candidate(cond, " (with PORK_PRE(" + shown + ") in place of " + instead + ", which wraps around, the proof holds)",
                  1);
      }
      const std::vector<std::string>& divisors = work[i].parts.front()->divisors;
      if (divisors.empty() || !divisionFailure(f.description)) continue;
      // the weaker first; a signed division also overflows at INT_MIN / -1,
      // which a positive divisor rules out. When the preconditions leave no
      // positive divisor, d != -1 (with d != 0 if zero may still come) is
      // tried last.
      std::vector<std::vector<std::string>> ops{{" != 0"}, {" > 0"}};
      if (std::ranges::any_of(*failures, [](const ProofFailure& g) { return divisionOverflow(g.description); })) {
        bool zero = std::ranges::any_of(
            *failures, [](const ProofFailure& g) { return g.description.starts_with("division by zero"); });
        ops.push_back(zero ? std::vector<std::string>{" != 0", " != -1"} : std::vector<std::string>{" != -1"});
      }
      for (const std::vector<std::string>& op : ops) {
        std::string cond;
        for (const std::string& d : divisors)
          for (const std::string& o : op) cond += (cond.empty() ? "" : " && ") + d + o;
        candidate(cond, " (with PORK_PRE(" + cond + ") the proof holds)", 0);
      }
    }
    auto tried = proveAll(tipPrograms, prover, jobs, tipProgramsClocks);
    std::set<std::pair<std::size_t, int>> tipped;
    for (const Tip& t : tips) {
      if (!tried[t.proof] || !tried[t.proof]->empty() || tipped.contains({t.job, t.group})) continue;
      if (t.sat && (!tried[*t.sat] || std::ranges::none_of(*tried[*t.sat], [](const ProofFailure& f) {
                      return f.description == kSatisfiableMarker;
                    })))
        continue;
      if (t.reach) {
        if (!tried[*t.reach]) continue;
        const CFunction& root = *work[t.job].parts.front();
        std::set<std::size_t> before = reachedIn(results[*work[t.job].reachTest], root);
        std::set<std::size_t> now = reachedIn(tried[*t.reach], root);
        std::set<std::size_t> onLine;
        for (std::size_t k : before)
          if (root.reach[k].line == t.line) onLine.insert(k);
        bool kept = onLine.empty() ? std::ranges::any_of(before, [&](std::size_t k) { return now.contains(k); })
                                   : std::ranges::all_of(onLine, [&](std::size_t k) { return now.contains(k); });
        if (!before.empty() && !kept) continue;
      }
      tipped.insert({t.job, t.group});
      work[t.job].verdict->reason += t.text;
    }
  }

  checkProofDependencies(jobOfUsr, silverInA, stoneAssumed);
  return unboundedByB;
}

void SilverRun::checkProofDependencies(const std::map<std::string, std::size_t>& jobOfUsr,
                                       const std::map<const Verdict*, SilverInA>& silverInA,
                                       const std::map<const Verdict*, Assumptions>& stoneAssumed) {
  // a caller that orders by a comparator from the program. A proved
  // order changes nothing. A counterexample is the reason, also over another
  // (a std algorithm that is not translated). A comparator whose order was
  // not proved keeps the caller from silver.
  for (const auto& [usr, g] : facts) {
    auto vt = verdicts.find(usr);
    if (vt == verdicts.end()) continue;
    Verdict& v = vt->second;
    if (v.kind != Verdict::Kind::silver && v.kind != Verdict::Kind::stone) continue;
    const auto own = jobOfUsr.find(usr);
    const CFunction* root = own != jobOfUsr.end() && !work[own->second].parts.empty() ? work[own->second].parts.front()
                                                                                       : nullptr;
    for (const auto& [calleeUsr, callee] : g.callees) {
      if (!calleeUsr.starts_with(kOrderPrefix)) continue;
      // SLV-203: the proof of this function checked the order itself.
      if (root != nullptr && root->orderChecked.contains(calleeUsr.substr(kOrderPrefix.size()))) continue;
      const std::string shown = callee.name;
      auto j = jobOfUsr.find(calleeUsr.substr(kOrderPrefix.size()));
      const Job* job = j != jobOfUsr.end() ? &work[j->second] : nullptr;
      if (job == nullptr || !job->orderProof) {
        if (v.kind == Verdict::Kind::silver) {
          v.kind = Verdict::Kind::stone;
          v.reason = "the comparator " + shown + " is not shown to be a strict weak order (its order is not proved)";
        }
        continue;
      }
      const ProofResult& r = results[*job->orderProof];
      if (r && r->empty()) continue;
      if (!r && v.kind != Verdict::Kind::silver) continue;
      // SLV-43: only caught callee throws is no counterexample to the order:
      // inconclusive, like a query without an answer. It keeps the caller's
      // own finding, and still keeps a clean caller from Silver.
      if (r && uncaughtFailures(*job->root, *r).empty() && v.kind != Verdict::Kind::silver) continue;
      v.kind = Verdict::Kind::stone;
      // The reason is now the comparator's: the findings and the inputs of
      // the proof it replaces are not its own.
      v.findings.clear();
      v.findingParts.clear();
      v.modelInputs.clear();
      const auto errors = r ? uncaughtFailures(*job->root, *r) : std::vector<ProofFailure>{};
      v.reason = "the comparator " + shown + " is not shown to be a strict weak order: " +
                 (!r                ? failedText(r.error())
                  : errors.empty() ? caughtThrowReason(caughtThrow(*job->root, *r))
                                   : reasonFor(errors, job->contracts));
      break;
    }
  }

  // BRZ-4: ett brutet flödeskrav (Analyse avgör Bronze före Silver) fäller
  // Silver, före fixpunkten så att anropare som bygger på eftervillkoret
  // också faller. Beviset gäller fortfarande körtidsfelen (oraklet).
  for (const Job& job : work) {
    Verdict& v = *job.verdict;
    if (v.kind != Verdict::Kind::silver || !v.bronze || v.bronze->empty()) continue;
    v.kind = Verdict::Kind::stone;
    v.reason.clear();
    v.runtimeProved = true;
  }

  // SLV-18: ett kontrakt får inte bevisas med sig självt. Leder det en funktion
  // bygger på (eftervillkor, implementationer bakom dispatch) tillbaka till den,
  // visar beviset bara att rekursionen är konsekvent, inte att den tar slut
  // (f och g med PORK_POST som anropar varandra).
  std::map<std::string, const Job*> jobOf;
  for (const Job& job : work) jobOf.emplace(job.root->usr, &job);
  auto reliesOn = [](const Job& job) {
    std::vector<const FunctionFacts*> out = job.relies;
    for (const auto& [g, method] : job.implementations) out.push_back(g);
    return out;
  };
  auto leadsTo = [&](const FunctionFacts* from, const std::string& target) {
    std::set<std::string> seen;
    // A work list by index: GCC 16 warned of a free of a non-heap pointer
    // (-Wfree-nonheap-object) for the stack's back()/pop_back() form, after
    // inlining; it reads the same functions in another order.
    std::vector<const FunctionFacts*> todo{from};
    for (std::size_t i = 0; i < todo.size(); ++i) {
      const FunctionFacts* g = todo[i];
      if (g->usr == target) return true;
      if (!seen.insert(g->usr).second) continue;
      if (auto it = jobOf.find(g->usr); it != jobOf.end())
        for (const FunctionFacts* h : reliesOn(*it->second)) todo.push_back(h);
    }
    return false;
  };
  for (const Job& job : work) {
    Verdict& v = *job.verdict;
    if (v.kind != Verdict::Kind::silver) continue;
    for (const FunctionFacts* g : reliesOn(job)) {
      if (!leadsTo(g, job.root->usr)) continue;
      v.kind = Verdict::Kind::stone;
      v.reason = "relies on the contract of '" + g->name + "', which leads back to '" + job.root->name +
                 "': recursion through contracts is not proved to terminate";
      break;
    }
  }

  // Ett bevis som bygger på ett eftervillkor gäller bara om det eftervillkoret
  // själv är bevisat. Upprepa tills inget ändras (kedjor av anrop).
  for (bool changed = true; changed;) {
    changed = false;
    for (const Job& job : work) {
      Verdict& v = *job.verdict;
      if (v.kind != Verdict::Kind::silver) continue;
      for (const FunctionFacts* g : job.relies) {
        if (verdicts.at(g->usr).kind == Verdict::Kind::silver) continue;
        v.kind = Verdict::Kind::stone;
        if (g->c && *g->c && !(*g->c)->exitType.empty())
          v.reason = "relies on the unproven exceptional contract of '" + g->name + "'";
        else
          v.reason = verdicts.at(g->usr).runtimeProved
                         ? "relies on the postcondition of '" + g->name + "', which is not bronze"
                         : "relies on the unproven postcondition of '" + g->name + "'";
        changed = true;
        break;
      }
      if (v.kind != Verdict::Kind::silver) continue;
      // SLV-130: model B proved the function for every size, assuming the
      // contracts it relies on; one of them proved only up to N elements
      // holds for no more. Model A's verdict, with its bound, stands (it
      // gives its inputs no more than the bound); without one, the
      // function is not silver.
      if (auto a = silverInA.find(&v); a != silverInA.end() && v.sizeBound == 0) {
        for (const FunctionFacts* g : job.relies) {
          const Verdict& gv = verdicts.at(g->usr);
          if (gv.sizeBound == 0) continue;
          if (a->second.silver) {
            v.assumptions = a->second.assumptions;
            v.provedFor = a->second.provedFor;
            v.sizeBound = std::max(a->second.sizeBound, gv.sizeBound);
          } else {
            v.kind = Verdict::Kind::stone;
            v.reason = "relies on the contract of '" + g->name + "', which is silver only up to " +
                       std::to_string(gv.sizeBound) + " elements, while model B gives it any size";
          }
          changed = true;
          break;
        }
      }
      if (v.kind != Verdict::Kind::silver) continue;
      // SLV-68: a std::span over a large array goes only to a function
      // proved for every size.
      for (const auto& [usr, n] : job.parts.front()->largeSpanCallees) {
        auto it = verdicts.find(usr);
        if (it == verdicts.end() || it->second.kind != Verdict::Kind::silver || it->second.sizeBound == 0) continue;
        auto f = facts.find(usr);
        v.kind = Verdict::Kind::stone;
        v.reason = "std::span from an array of " + std::to_string(n) + " elements above --vector-bound + " +
                   "--vector-growth to '" + (f != facts.end() ? f->second.name : usr) + "', which is silver only up to " +
                   std::to_string(it->second.sizeBound) + " elements";
        changed = true;
        break;
      }
      if (v.kind != Verdict::Kind::silver) continue;
      for (const auto& [g, method] : job.implementations) {
        if (verdicts.at(g->usr).kind == Verdict::Kind::silver && verdicts.at(g->usr).provedFor.empty()) continue;
        v.kind = Verdict::Kind::stone;
        v.reason = method == kDestroysUnknown
                       ? "destroys an object of a class derived from a polymorphic type, and the destructor '" +
                             g->name + "' is not silver"
                       : "relies on the contract of '" + method + "', and the implementation '" + g->name +
                             "' is not silver";
        changed = true;
        break;
      }
    }
  }

  // En Silver-dom som togs tillbaka (Liskov, SLV-18, fixpunkten, SLV-52):
  // Stone-antagandena gäller igen, modellens gränser och döda satser inte
  // Ett brutet flödeskrav (runtimeProved) behåller beviset.
  for (const Job& job : work) {
    Verdict& v = *job.verdict;
    if (v.kind == Verdict::Kind::silver || v.runtimeProved) continue;
    v.assumptions = stoneAssumed.at(job.verdict);
    v.deadCode.clear();
  }


  // SLV-43: beviset visar att inget kast nås (också i anropade funktioner,
  // som antingen ingår i programmet eller själva är Silver): antagandet att
  // funktionen kan kasta gäller inte längre.
  // SLV-249: a declared exit is proved to escape only under its guard. It
  // is a proved clause, and the STN-83 assumption `throws E` of its type
  // stays, distinct from it.
  for (const Job& job : work)
    if (job.verdict->kind == Verdict::Kind::silver) {
      const CFunction& c = *job.parts.front();
      const std::string kept = c.exitType.empty() ? std::string() : "throws " + c.exitType;
      std::erase_if(job.verdict->assumptions,
                    [&](const Assumption& a) { return a.text.starts_with("throws ") && a.text != kept; });
      job.verdict->provedExitType = c.exitType;
      job.verdict->provedExitGuard = c.exitGuard;
    }

  // SLV-81: a loop's constant count from the code is checked by its counter
  // in the proof, so it is no assumption; it moves to `derived`.
  for (const Job& job : work) {
    Verdict& v = *job.verdict;
    std::erase_if(v.assumptions, [&](const Assumption& a) {
      if (!a.text.starts_with("loop at line ")) return false;
      v.derived.insert(a.text);
      return true;
    });
  }
}

void SilverRun::suggestBounds() {
  // A restricted proof only supports advice. A counterexample on a
  // subset of legal inputs is a finding for the original function.
  // Do not mix a value hint with a size bound
  // or with assumptions from another function's contract.
  unsigned budget = 24;
  for (const Job& job : work) {
    const auto& root = *job.parts.front();
    const auto& result = results[job.proof];
    auto& v = *job.verdict;
    if ((root.boundCandidates.empty() && root.boundSkip.empty()) || !v.limitHit ||
        v.kind != Verdict::Kind::stone || !v.findings.empty())
      continue;
    const auto& program = programs[job.proof];
    const auto& witness = root.boundWitness.empty() ? root.satisfiable : root.boundWitness;
    auto skipReason = [&]() -> std::string {
      if (!root.proofDomain.empty()) return "explicit proof range";
      if (!root.boundSkip.empty()) return root.boundSkip;
      if (job.selfTest && !hasWitness(results[*job.selfTest])) return "preconditions unconfirmed";
      if (result || (!run.empty() && !run[job.proof]) || result.error().notRun)
        return "no safety proof timeout or conflict limit";
      if (result.error().outOfMemoryAt) return "memory limit";
      if (!result.error().timedOut && !result.error().gaveUpAt) return "solver failure";
      if (boundOf(job) && root.receiverBounds.empty()) return "size-bounded model";
      if (!job.relies.empty()) return "relies on call contracts";
      if (!job.implementations.empty() || !job.lsp.empty() || job.orderProof)
        return "additional proof obligations";
      if (job.reachTest) {
        const auto& reach = results[*job.reachTest];
        auto reached = [&](const CFunction& c) { return reachedIn(reach, c).size() == c.reach.size(); };
        if (!reach || !reached(root) ||
            !std::ranges::all_of(job.inlined, [&](const auto& in) { return reached(*in.first); }))
          return "reachability unconfirmed";
      }
      if (witness.empty() || root.entry.empty() || !program.ends_with(root.entry))
        return "no matching witness program";
      if (!budget) return "run budget exhausted";
      return {};
    };
    if (auto why = skipReason(); !why.empty()) {
      v.reason += " (bound search skipped: " + why + ")";
      continue;
    }
    ProofBudget::Scope scope(job.clock);
    if (ProofBudget::expired()) continue;
    const auto sat = program.substr(0, program.size() - root.entry.size()) + witness;
    unsigned tried = 0;
    std::string attempts;
    enum class Probe { proved, inconclusive, stop, finding };
    auto display = [&](const std::string& condition) {
      auto it = root.receiverBounds.find(condition);
      return it == root.receiverBounds.end() ? condition : it->second;
    };
    auto probe = [&](const std::string& condition) {
      if (ProofBudget::expired()) return Probe::stop;
      if (!attempts.empty()) attempts += ", ";
      attempts += display(condition);
      ++tried;
      --budget;
      const auto define = "#define PORK_TRY_PRE (" + condition + ")\n";
      if (!hasWitness(prover.prove(define + sat))) return Probe::inconclusive;
      auto check = prover.prove(define + program);
      if (!check) {
        if (!check.error().outOfMemoryAt && (check.error().timedOut || check.error().gaveUpAt))
          return Probe::inconclusive;
        return Probe::stop;
      }
      if (check->empty()) return Probe::proved;
      // SLV-43: only caught callee throws under the bound: not proved, and
      // no finding.
      const auto errors = uncaughtFailures(*job.root, *check);
      if (errors.empty()) return Probe::inconclusive;
      v.reason = reasonFor(errors, job.contracts);
      v.findings = findingsFor(errors, job.contracts);
      v.findingParts = findingPartsFor(errors, job.contracts);
      v.modelInputs = reportedFailure(errors).modelInputs;
      v.limitHit = false;
      return Probe::finding;
    };
    for (const auto& condition : root.boundCandidates) {
      if (!budget || tried == 6) break;
      if (boundOf(job) && !root.receiverBounds.contains(condition)) continue;
      auto answer = probe(condition);
      if (answer == Probe::inconclusive) continue;
      if (answer != Probe::proved) break;
      std::string best = condition, unresolved;
      if (auto it = root.widerBounds.find(condition); it != root.widerBounds.end()) {
        for (const auto& wider : it->second) {
          if (!budget || tried == 6) break;
          answer = probe(wider);
          if (answer != Probe::proved) {
            unresolved = " (larger range unconfirmed for " + wider + ")";
            break;
          }
          best = wider;
        }
      }
      if (answer != Probe::finding) {
        v.reason += " (with PORK_PROVED_FOR(" + display(best) + ") the Silver proof holds";
        if (auto bound = boundOf(job)) v.reason += " up to " + std::to_string(bound) + " elements";
        v.reason += ")" + unresolved;
      }
      attempts.clear();
      break;
    }
    if (v.limitHit && !attempts.empty())
      v.reason += " (bound search inconclusive, tried " + attempts + ")";
  }
}

void SilverRun::nameCallResults() {
  // SLV-107: cbmc names the value that a called function returns by the
  // function's C name (`100 / return_value_f_zero_of_c69618ed`); the reason
  // names the C++ call instead (`100 / zero_of(...)`).
  std::vector<std::pair<std::string, std::string>> calls;
  for (const auto& [usr, g] : facts)
    if (g.c && *g.c && !(*g.c)->name.empty()) calls.emplace_back("return_value_" + (*g.c)->name, g.name + "(...)");
  for (const Job& job : work)
    if (job.verdict->reason.find("return_value_") != std::string::npos)
      for (const auto& [c, cxx] : calls) replaceWord(job.verdict->reason, c, cxx);
}

void SilverRun::listUncheckedChecks() {
  // SLV-150: a function that got no proof of its own (no answer, a bound of
  // the model, a form that is not translated) names the checks of its own
  // code that are not done, as the prover lists them in its proof program:
  // `unknown` without a program.
  std::map<const Verdict*, const Job*> jobOfVerdict;
  for (const Job& job : work) jobOfVerdict.emplace(job.verdict, &job);
  std::vector<std::pair<Verdict*, const Job*>> listed;
  for (const FunctionFacts* f : todo) {
    Verdict& v = verdicts.at(f->usr);
    // SLV-100: not proved here by choice; the run that proves it says.
    if (v.kind != Verdict::Kind::stone || v.reason.empty() || v.reason == kNotProvedInThisRun) continue;
    std::string kind = notSilverKind(v.reason);
    if (kind != "no answer" && kind != "model limit" && !unsupportedKind(kind)) continue;
    auto it = jobOfVerdict.find(&v);
    if (it == jobOfVerdict.end()) v.unchecked = {"unknown"};
    else listed.emplace_back(&v, it->second);
  }
  std::atomic<std::size_t> nextListed{0};
  auto lister = [&] {
    for (std::size_t i = nextListed++; i < listed.size(); i = nextListed++) {
      auto [v, job] = listed[i];
      ProofBudget::Scope scope(job->clock);
      auto found = prover.checks(programs[job->proof]);
      v->unchecked = found ? uncheckedItems(*found, job->parts.front()->name, job->root->name) : std::vector<std::string>{"unknown"};
    }
  };
  {
    std::vector<std::jthread> threads;
    for (std::size_t t = 1; t < std::min<std::size_t>(std::max(jobs, 1u), listed.size()); ++t)
      threads.emplace_back(lister);
    lister();
  }
}

std::vector<ContractProbe> SilverRun::collectContractProbes(const std::set<std::size_t>& unboundedByB) {
  // The input model and the selection belong to the final verdict. A
  // model B proof can regain a size bound through its callees (SLV-130).
  std::vector<ContractProbe> probes;
  for (std::size_t i = 0; i < work.size(); ++i) {
    auto& job = work[i];
    if (job.verdict->kind != Verdict::Kind::silver || job.parts.front()->goldEntry.empty()) continue;
    if (job.probe && job.verdict->sizeBound == 0 && unboundedByB.contains(i))
      job.probe->insert(0, "#define PORK_VECTOR_B\n");
    if (job.uniqueness && job.verdict->sizeBound == 0 && unboundedByB.contains(i))
      job.uniqueness->insert(0, "#define PORK_VECTOR_B\n");
    if (job.exitGuard && job.verdict->sizeBound == 0 && unboundedByB.contains(i))
      job.exitGuard->insert(0, "#define PORK_VECTOR_B\n");
    probes.push_back({job.root->usr, std::move(job.probe), run.empty() || run[job.proof], std::move(job.uniqueness),
                      job.parts.front()->proofDomain, job.root->line, job.root->column, std::move(job.exitGuard),
                      job.parts.front()->goldEntry == kNoNormalExit});
  }
  return probes;
}

}  // namespace

std::vector<ContractProbe> silver(
    const FactsMap& facts, std::map<std::string, Verdict>& verdicts, IProver& prover,
    unsigned jobs, const std::function<bool(const FunctionFacts&)>& wanted,
    const std::function<bool(const FunctionFacts&)>& chosen,
    const std::function<void(std::size_t, std::size_t)>& progress,
    const std::map<std::string, bool>& receiptCharUnsigned, unsigned budgetSeconds, bool safetyFirst, std::set<std::string>* attempted,
    const std::set<std::string>* roots, const ProofFinished& proofDone) {
  SilverRun analysis{facts, verdicts, prover, jobs, wanted, chosen, progress, receiptCharUnsigned,
                     budgetSeconds, safetyFirst, attempted, roots, proofDone};
  analysis.planProofs();
  analysis.selectPrograms();
  analysis.provePrograms();
  const auto unboundedByB = analysis.evaluateVerdicts();
  analysis.suggestBounds();
  analysis.nameCallResults();
  analysis.listUncheckedChecks();
  return analysis.collectContractProbes(unboundedByB);
}

std::vector<std::string> uncheckedItems(const std::vector<ProgramCheck>& checks, const std::string& function,
                                        const std::string& name) {
  // In the order of their first line; each kind once, with its lines.
  std::vector<std::pair<std::string, std::set<unsigned>>> kinds;
  for (const ProgramCheck& c : checks) {
    // the function's own code: its body, and the entry and loops the
    // translation makes of it (`f__entry`, `f__l1`)
    if (c.function != function && !c.function.starts_with(function + "__")) continue;
    std::string kind = c.kind;
    if (kind == "assertion") {
      if (modelFinding(c.description)) continue;  // where the model ends, not a check of the program
      constexpr std::string_view pre = "precondition of '";
      std::size_t end = c.description.starts_with(pre) ? c.description.find('\'', pre.size()) : std::string::npos;
      if (end != std::string::npos) kind = cxxNames(c.description.substr(0, end + 1));
      else if (c.description.find("conversion out of range") != std::string::npos) kind = "conversion";
      else if (c.description.find(" throws ") != std::string::npos) kind = "exception";
      // its own precondition, which its body checks for its callers and its
      // proof assumes
      if (kind == std::string(pre) + name + "'") continue;
    }
    auto it = std::ranges::find(kinds, kind, &std::pair<std::string, std::set<unsigned>>::first);
    if (it == kinds.end()) it = kinds.insert(kinds.end(), {kind, {}});
    if (c.line != 0) it->second.insert(c.line);
  }
  std::ranges::stable_sort(kinds, {}, [](const auto& k) { return k.second.empty() ? 0u : *k.second.begin(); });
  std::vector<std::string> out;
  for (const auto& [kind, lines] : kinds) {
    std::string item = kind;
    if (!lines.empty()) {
      item += lines.size() == 1 ? " (line " : " (lines ";
      bool first = true;
      for (unsigned l : lines) {
        item += (first ? "" : ", ") + std::to_string(l);
        first = false;
      }
      item += ")";
    }
    out.push_back(std::move(item));
  }
  return out;
}

namespace {


// p ligger inom q: samma plats eller en del av den ("t.total@T" inom "t").
bool inside(const std::string& p, const std::string& q) {
  return p == q || (p.size() > q.size() && p.starts_with(q) && (p[q.size()] == '.' || p[q.size()] == '['));
}

// "t.total@Totals" -> "t.total" (för utskrift).
std::string plain(const std::string& p) {
  std::string out;
  bool skip = false;
  for (char c : p) {
    if (c == '@') skip = true;
    else if (c == '.' || c == '[') skip = false;
    if (!skip) out += c;
  }
  return out;
}

}  // namespace

void flowOracle(const FactsMap& facts, std::map<std::string, Verdict>& verdicts,
                const std::map<std::string, FlowSummary>& flows, IProver& prover, unsigned jobs, bool selfTest,
                const std::function<void(std::size_t, std::size_t)>& progress) {
  struct Probe {
    Verdict* verdict;
    std::string leaf;
    std::set<std::string> deps;
    std::size_t program;
  };
  std::vector<Probe> probes;
  std::vector<std::string> programs;
  const ContractMap none;
  for (const auto& [usr, s] : flows) {
    const FunctionFacts& f = facts.at(usr);
    Verdict& v = verdicts.at(usr);
    if (!s.known) continue;
    if (v.kind != Verdict::Kind::silver && !v.runtimeProved) {
      v.flowOracle.push_back("untested: not silver");
      continue;
    }
    const CFunction& root = **f.c;
    if (!root.oracle) {
      v.flowOracle.push_back("untested: " + root.oracleWhy);
      continue;
    }
    // Programmet: funktionen och allt den anropar, med kod. Ett kontrakt ger
    // godtyckliga värden (två körningar kan skilja sig utan att indata gör
    // det), så funktioner som når ett kontrakt prövas inte.
    std::vector<const CFunction*> parts;
    std::string why;
    for (const FunctionFacts* g : closure(facts, none, f)) {
      if (!g->c || !*g->c) {
        why = "'" + g->name + "' is not translated";
        break;
      }
      const CFunction& c = **g->c;
      if (g != &f && modular(*g)) why = "calls '" + g->name + "', which has a postcondition contract";
      else if (!c.inherits.empty()) why = "inherited precondition";
      for (const auto& [callee, unused] : g->callees)
        if (callee.starts_with(kDispatchPrefix)) why = "dispatching call";
      if (!why.empty()) break;
      parts.push_back(&c);
      if (charUnsigned(c) != charUnsigned(*parts.front())) {
        why = charMix("'" + f.name + "'", *parts.front(), "'" + g->name + "'");
        break;
      }
    }
    if (why.empty()) {
      // Ett anrop till en annan TU använder översättningen om den finns med
      // (som i silver()); då är det inget kontrakt. Nycklarna är C-namnen.
      std::set<std::string> defined;
      for (const CFunction* c : parts) defined.insert(c->name);
      std::set<std::string> replaced;  // kontrakt vars funktion finns översatt
      for (const CFunction* c : parts)
        for (const auto& [name, contract] : c->externals) {
          if (!defined.contains(name)) why = "calls a function without translation";
          if (!contract.empty()) replaced.insert(contract);
        }
      for (const CFunction* c : parts)
        for (const auto& [name, cxx] : c->contracts)
          if (why.empty() && !defined.contains(name) && !replaced.contains(name))
            why = "calls the contract of '" + cxx + "'";
    }
    if (!why.empty()) {
      v.flowOracle.push_back("untested: " + why);
      continue;
    }
    // SLV-125: the loops unrolled. A loop proved by induction starts a later
    // round from any value of the locals it writes; that value is no input
    // of the function, and the oracle would take it for a dependence.
    // A free choice of a model (the order of equivalent elements after an
    // unstable sort) is fixed here: arbitrary, it would differ between the
    // two runs with the same inputs and look like a dependence.
    std::string program = "#define PORK_UNROLL 1\n#define PORK_FLOW_ORACLE 1\n";
    std::set<std::string> declared;
    for (const CFunction* c : parts)
      for (const auto& [key, text] : c->decls)
        if (declared.insert(key).second) program += text;
    for (const CFunction* c : parts) program += c->prototype;
    for (const CFunction* c : parts) program += c->definition;
    program += root.entry.substr(0, root.entry.find("void pork_harness(void)"));

    const FlowOracleHarness& h = *root.oracle;
    std::size_t before = probes.size();
    for (const OracleLeaf& out : h.leaves) {
      if (!out.output) continue;
      // Vad delen kan bero på: utdatan som täcker den (eller ingen: oförändrad).
      std::set<std::string> deps;
      bool covered = false;
      for (const auto& [o, d] : s.deps)
        if (inside(out.path, o)) {
          covered = true;
          deps.insert(d.begin(), d.end());
        }
      if (!covered) deps.insert(out.path);
      if (selfTest) {  // tappa ett beroende (inte det egna ingångsvärdet), med sina delar
        for (const std::string& d : deps)
          if (!inside(out.path, d) && !inside(d, out.path)) {
            std::string drop = d;
            std::erase_if(deps, [&](const std::string& x) { return inside(x, drop) || inside(drop, x); });
            break;
          }
      }
      std::string text = "void pork_harness(void)\n{\n" + h.setup;
      for (const OracleLeaf& in : h.leaves) {
        if (in.path == "return" || in.path.starts_with("return.") || in.path.starts_with("return[")) continue;
        bool fixed = std::ranges::any_of(deps, [&](const std::string& d) { return inside(in.path, d) || inside(d, in.path); });
        if (fixed) text += "  __CPROVER_assume(" + in.assume + ");\n";
      }
      text += h.run + "  __CPROVER_assert(" + out.compare + ", \"" + kOracleMarker + "\");\n}\n";
      probes.push_back({&v, out.path, std::move(deps), programs.size()});
      programs.push_back(program + text);
    }
    if (probes.size() == before) v.flowOracle.push_back("untested: no outputs");
  }

  auto results = proveAll(programs, prover, jobs, {}, {}, progress);
  std::map<Verdict*, std::pair<unsigned, unsigned>> counts;  // (prövade, hål)
  std::map<Verdict*, unsigned> untested;
  for (const Probe& p : probes) {
    const ProofResult& r = results[p.program];
    auto& [tested, holes] = counts[p.verdict];
    if (!r) {
      p.verdict->flowOracle.push_back("untested " + plain(p.leaf) + ": prover failed: " + r.error().message);
      ++untested[p.verdict];
      continue;
    }
    ++tested;
    if (std::ranges::any_of(*r, [](const ProofFailure& f) { return f.description == kOracleMarker; })) {
      ++holes;
      std::string d;
      for (const std::string& x : p.deps) d += (d.empty() ? "" : ", ") + plain(x);
      p.verdict->flowOracle.push_back("HOLE " + plain(p.leaf) + " depends on more than {" + d + "}");
    }
  }
  // `ok` bara när varje prov besvarades; annars
  // står noten om ett flöde som oraklet inte prövade kvar (Analyse).
  for (auto& [v, c] : counts) {
    if (c.second != 0 || c.first == 0) continue;
    unsigned missing = untested.contains(v) ? untested.at(v) : 0;
    v->flowOracle.push_back(missing == 0 ? "ok (" + std::to_string(c.first) + " parts)"
                                         : "partly checked (" + std::to_string(c.first) + " of " +
                                               std::to_string(c.first + missing) + " parts)");
  }
}

}  // namespace pork

namespace pork {

namespace {

// SLV-259: why the heap of a call of `root` cannot be counted, from the
// STN-270 events of root and of everything it calls, or "" when every
// request is one the translation counts (new and std::make_unique, each
// checked again by CFunction::heapUncounted, and the library operations
// with a line in `summary` that the translation counted at that call,
// CFunction::heapCounted). `parts` gets the functions whose bodies the
// query runs, `assumed` the PORK_NO_ALLOC beliefs.
std::string heapGate(const FactsMap& facts, const std::map<std::string, Verdict>& verdicts, const HeapSummary& summary,
                     const FunctionFacts& root, std::vector<const FunctionFacts*>& parts,
                     std::set<std::string>& assumed) {
  std::set<std::string> walked;
  // Each counted call takes one event.
  // A constructor's event names its parameters; its line does not.
  auto counted = [&summary](std::multiset<std::string>& left, const AllocEvent& e) {
    const std::string what = e.what.substr(0, e.what.find('('));
    if (!summary.members.contains(what)) return false;
    auto it = left.find(what + "@" + e.file + ":" + std::to_string(e.line));
    if (it == left.end()) return false;
    left.erase(it);
    return true;
  };
  auto nothing = [&](const std::string& usr) {
    auto v = verdicts.find(usr);
    if (v == verdicts.end() || !v->second.allocationAnswered || v->second.allocation) return false;
    assumed.insert(v->second.allocationAssumed.begin(), v->second.allocationAssumed.end());
    return true;
  };
  auto site = [](const AllocEvent& e, const FunctionFacts& in) {
    return allocationText(AllocSite{e.what, e.file, e.line, e.implicit, "", in.name});
  };
  std::string why;
  std::function<void(const FunctionFacts&)> walk = [&](const FunctionFacts& g) {
    if (!why.empty() || !walked.insert(g.usr).second) return;
    if (g.trusted) {
      why = "the trusted function '" + g.name + "' is not modelled";
      return;
    }
    parts.push_back(&g);
    std::multiset<std::string> left;
    if (g.c && *g.c) left.insert((**g.c).heapCounted.begin(), (**g.c).heapCounted.end());
    for (const AllocEvent& e : g.allocEvents) {
      if (!why.empty()) return;
      switch (e.kind) {
        case AllocEvent::Kind::own:
          if (e.what.starts_with("new ") || e.what == "std::make_unique" || counted(left, e)) break;
          // The translation names why a std::vector is not counted.
          if ((e.what.starts_with("std::vector") || e.what.starts_with("std::basic_string")) && g.c && *g.c && !(**g.c).heapUncounted.empty())
            why = (**g.c).heapUncounted;
          else
            why = site(e, g) + (e.what.starts_with("std::vector") || e.what.contains("basic_string")
                                    ? " is not counted yet"
                                    : " is not modelled");
          break;
        case AllocEvent::Kind::assumed: assumed.insert("no allocation in " + e.what); break;
        case AllocEvent::Kind::call: {
          if (nothing(e.usr)) break;
          auto it = facts.find(e.usr);
          if (it == facts.end()) why = site(e, g) + " is not modelled";
          else if (modular(it->second)) why = "heap of " + it->second.name + " is not in its contract";
          else walk(it->second);
          break;
        }
        case AllocEvent::Kind::closed:
          if (!nothing(e.usr)) why = site(e, g) + " (a dispatching call) is not modelled";
          break;
      }
    }
  };
  walk(root);
  return why;
}

// The digits of a trace input "    <name> = <value>" in `inputs`.
std::optional<std::int64_t> traceNumber(const std::string& inputs, std::string_view name) {
  const std::string key = "    " + std::string(name) + " = ";
  auto at = inputs.find(key);
  if (at == std::string::npos) return std::nullopt;
  at += key.size();
  std::size_t end = at;
  if (end < inputs.size() && inputs[end] == '-') ++end;
  while (end < inputs.size() && std::isdigit(static_cast<unsigned char>(inputs[end]))) ++end;
  std::int64_t value = 0;
  auto [ptr, ec] = std::from_chars(inputs.data() + at, inputs.data() + end, value);
  if (ec != std::errc{} || ptr == inputs.data() + at) return std::nullopt;
  return value;
}

}  // namespace

void heapBounds(const FactsMap& facts, std::map<std::string, Verdict>& verdicts, const HeapSummary& summary,
                IProver& prover, unsigned jobs, const std::function<void(std::size_t, std::size_t)>& progress) {
  struct Search {
    Verdict* verdict;
    std::string program;  // without the PORK_HEAP_BOUND line
    std::set<std::string> assumed;
    unsigned upTo = 0;
    std::int64_t b = 0;
    unsigned counterexamples = 0;
    bool done = false;
  };
  std::vector<Search> searches;
  for (auto& [usr, v] : verdicts) {
    if (!v.heapShown || v.heapBound || !v.heapUnknown.empty()) continue;
    auto f = facts.find(usr);
    if (f == facts.end() || !f->second.c || !*f->second.c || (**f->second.c).heapEntry.empty()) {
      v.heapUnknown = "the function was not translated with --heap";
      continue;
    }
    std::vector<const FunctionFacts*> walked;
    std::set<std::string> assumed;
    if (std::string why = heapGate(facts, verdicts, summary, f->second, walked, assumed); !why.empty()) {
      v.heapUnknown = why;
      continue;
    }
    // The program as the flow oracle builds it (SLV-125's loops unrolled,
    // so that no induction step leaves the counters out), with the bodies
    // of the functions the gate walked and the contracts of the callees
    // that allocate nothing.
    const ContractMap none;
    std::vector<const CFunction*> parts;
    std::set<const CFunction*> asContract;
    std::string why;
    const auto inProgram = closure(facts, none, f->second);
    // A function that may request, which the proof does not run (a
    // destructor the translation leaves out), would go uncounted.
    for (const FunctionFacts* g : walked)
      if (why.empty() && std::ranges::find(inProgram, g) == inProgram.end())
        why = "heap of " + g->name + " is not in the proof";
    for (const FunctionFacts* g : inProgram) {
      if (!why.empty()) break;
      if (!g->c || !*g->c) {
        why = "'" + g->name + "' is not translated";
        break;
      }
      const CFunction& c = **g->c;
      const bool body = std::ranges::find(walked, g) != walked.end();
      if (!body) {
        if (!modular(*g)) {
          // A callee whose answer is nothing has no request, but its body
          // is in the program; it was translated with --heap too.
          if (!c.heapUncounted.empty()) why = c.heapUncounted;
        } else {
          asContract.insert(&c);
        }
      } else if (!c.heapUncounted.empty()) {
        why = c.heapUncounted;
      }
      if (!c.inherits.empty()) why = "the heap query of an inherited precondition is not built yet";
      for (const auto& [callee, unused] : g->callees)
        if (callee.starts_with(kDispatchPrefix)) why = "the heap query of a dispatching call is not built yet";
      if (!why.empty()) break;
      parts.push_back(&c);
      if (charUnsigned(c) != charUnsigned(*parts.front())) {
        why = charMix("'" + f->second.name + "'", *parts.front(), "'" + g->name + "'");
        break;
      }
    }
    if (!why.empty()) {
      v.heapUnknown = why;
      continue;
    }
    std::string program;
    if (auto cookie = summary.constants.find("cookie"); cookie != summary.constants.end())
      program += "#define PORK_HEAP_COOKIE " + std::to_string(cookie->second) + "ull\n";
    if (auto small = summary.constants.find("small_string"); small != summary.constants.end())
      program += "#define PORK_HEAP_SMALL_STRING " + std::to_string(small->second) + "ul\n";
    program += "#define PORK_UNROLL 1\n";
    std::set<std::string> declared;
    for (const CFunction* c : parts)
      for (const auto& [key, text] : c->decls)
        if (declared.insert(key).second) program += text;
    std::set<std::string> defined;
    for (const CFunction* c : parts) defined.insert(c->name);
    for (const CFunction* c : parts)
      for (const auto& [name, contract] : c->externals)
        if (!contract.empty() && !defined.contains(name) && declared.insert("#define " + name).second)
          program += "#define " + name + " " + contract + "\n";
    for (const CFunction* c : parts)
      for (const auto& [name, decl] : c->bodiless)
        if (!defined.contains(name) && declared.insert("bodiless " + name).second) program += decl;
    for (const CFunction* c : parts) program += c->prototype;
    for (const CFunction* c : parts) program += asContract.contains(c) ? c->contract : c->definition;
    program += parts.front()->heapEntry;
    unsigned upTo = 0;
    for (const CFunction* c : parts) upTo = std::max(upTo, c->sizeBound);
    searches.push_back({&v, std::move(program), std::move(assumed), upTo});
  }

  // SLV-260: at most eight queries per function, one round at a time.
  constexpr std::int64_t kLimit = std::int64_t{1} << 62;
  for (unsigned round = 0; round < 8; ++round) {
    std::vector<std::string> programs;
    std::vector<Search*> asked;
    for (Search& s : searches)
      if (!s.done) {
        programs.push_back("#define PORK_HEAP_BOUND " + std::to_string(s.b) + "ll\n" + s.program);
        asked.push_back(&s);
      }
    if (programs.empty()) break;
    auto results = proveAll(programs, prover, jobs, {}, {}, progress);
    for (std::size_t i = 0; i < asked.size(); ++i) {
      Search& s = *asked[i];
      Verdict& v = *s.verdict;
      const ProofResult& r = results[i];
      if (!r) {
        s.done = true;
        v.heapUnknown = r.error().timedOut || r.error().outOfMemoryAt != 0 || r.error().gaveUpAt != 0
                            ? "no answer to the heap query"
                            : "the heap query failed: " + r.error().message;
        continue;
      }
      if (r->empty()) {
        s.done = true;
        v.heapBound = static_cast<std::uint64_t>(s.b);
        v.heapUpTo = s.upTo;
        v.assumptions.insert(Assumption("libstdc++ allocation sizes"));
        for (const std::string& a : s.assumed) v.assumptions.insert(Assumption(a));
        continue;
      }
      auto bound = std::ranges::find_if(*r, [](const ProofFailure& f) { return f.description == kHeapMarker; });
      if (bound == r->end()) {
        // The normal proof showed the other checks; one that fails here
        // is outside what the heap query can answer (an unrolled loop).
        s.done = true;
        v.heapUnknown = "the heap query failed: " + r->front().description;
        continue;
      }
      if (traceNumber(bound->modelInputs, kHeapOverflowInput).value_or(0) != 0) {
        s.done = true;
        v.heapUnknown = "heap arithmetic overflows";
        continue;
      }
      ++s.counterexamples;
      auto peak = traceNumber(bound->modelInputs, kHeapPeakInput);
      std::int64_t next = s.b == 0 ? 1 : 2 * s.b;
      if (s.counterexamples <= 3 && peak && *peak > s.b) next = *peak;
      if (s.b >= kLimit || next >= kLimit || round == 7) {
        s.done = true;
        v.heapUnknown = "no heap bound found within 8 proofs";
        continue;
      }
      s.b = next;
    }
  }
}

}  // namespace pork
