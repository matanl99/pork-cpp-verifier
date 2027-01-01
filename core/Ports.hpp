#pragma once

#include "Facts.hpp"
#include "StackUsage.hpp"

#include <cstddef>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pork {

// Inkommande port: varifrån fakta om funktionsdefinitioner kommer.
// Adapter i produktion: clang/LibTooling. I test: en fejk med handskrivna fakta.
class IFactsSource {
 public:
  virtual ~IFactsSource() = default;
  // Fel (t.ex. kompileringsfel) => inga fakta alls. Ett halvt AST ger inga garantier.
  virtual std::expected<FactsMap, std::string> collect() = 0;
  // Efter collect(): krav utanför funktionskroppar (BRZ-6), sorterade. Samma
  // förekomst (occurrence) kan stå flera gånger med olika visningsläge.
  virtual std::vector<StrayRequirement> strayRequirements() const { return {}; }
  // Efter collect(): platser ("fil:rad") där projektkod döljs för analysen med
  // PORK_ANALYSIS (STN-128), sorterade. Då gäller trust-filen inte för
  // funktioner som deklareras i projektet.
  virtual std::vector<std::string> hiddenCode() const { return {}; }
  // After collect(), when the source was asked for linker names: the
  // link-level call graph of every unit (SLV-251), else nullptr.
  virtual const StackGraph* stackGraph() const { return nullptr; }
  // Efter collect(): varningar om trust-filen (STN-4: `type X` som inte
  // namnger någon bibliotekstyp i de analyserade källorna), sorterade.
  virtual std::vector<std::string> trustWarnings() const { return {}; }
};

// Ett körtidsfel (eller saknat kontrakt) som bevisaren hittade.
// Början på texten för ett fynd om loopgränsen (--unwind): bevisarnas unwinding
// assertions och varvräknaren i C (SLV-81). Sådana fynd redovisas efter de
// andra (reasonFor), som när de bara kom från bevisarens kontroll efter loopen.
inline constexpr std::string_view kLoopBoundFailure = "loop proof reached the unrolling limit of ";
inline std::string loopBoundFailure(unsigned unwind) {
  return std::string(kLoopBoundFailure) + std::to_string(unwind) + " steps (raise --unwind)";
}

// A finding about the model rather than the program: a loop bound, a
// container that may grow beyond the model (raise --vector-growth), a span
// whose elements get new values above --vector-bound + --vector-growth, an
// operation of model A in model B (SLV-130). Such a finding says where the
// model ends, not that the program has an error there; a run-time error
// found in the same proof is reported before it (SLV-145), and the search
// pass does not take it for the answer (SLV-104).
inline bool modelFinding(std::string_view d) {
  // SLV-209: classic binary search requires partitioning. NaN alone
  // restricts our model, even when the partition is valid.
  return d.starts_with("std::binary_search with NaN in search operands") ||
         d.starts_with("std::lower_bound with NaN in search operands") ||
         d.starts_with("std::upper_bound with NaN in search operands") ||
         d.starts_with(kLoopBoundFailure) || d.find("raise --") != std::string_view::npos ||
         d.find("--vector-bound + --vector-growth") != std::string_view::npos ||
         d.find("an operation of model A in model B") != std::string_view::npos;
}

inline constexpr std::string_view kDiamondArithmetic = "/* pork: diamond variable arithmetic */";
inline constexpr std::string_view kDiamondDivision = "/* pork: diamond constant division */";
// DIA-4: every other equality query of PORK_EQUIVALENT. With
// --diamond-bitwuzla and Bitwuzla installed it is tried there first; a
// timeout or a crash there goes on to the usual SAT run, so that no answer
// of that run is lost.
inline constexpr std::string_view kDiamondEquality = "/* pork: diamond equality */";
// DIA-8: the property of the loop-free round obligations O2 and O3.
inline constexpr std::string_view kDiamondRounds = "pork: the rounds differ";

// SLV-81, SLV-86: en loop med ett konstant antal varv K över --unwind
// får gränsen K, och programmet säger hur många varv bevisaren behöver med
// markören `/* pork: rounds K+1 */` (i texten: också i cachens nyckel).
inline constexpr std::string_view kRoundsMarker = "/* pork: rounds ";
inline unsigned programRounds(std::string_view program) {
  unsigned most = 0;
  for (std::size_t at = program.find(kRoundsMarker); at != std::string_view::npos;
       at = program.find(kRoundsMarker, at + 1)) {
    unsigned n = 0;
    for (std::size_t i = at + kRoundsMarker.size(); i < program.size() && program[i] >= '0' && program[i] <= '9'; ++i)
      n = n * 10 + static_cast<unsigned>(program[i] - '0');
    most = n > most ? n : most;
  }
  return most;
}

// SLV-81: a loop from the source whose bound pork cannot see (`while
// (take(' ') || take('\t'))` over a string) is unrolled to --unwind, though
// it ends within the model's sizes. A proof program with such a loop is
// first proved with PORK_CAP + 1 rounds (the largest size of the model, one
// more than pork's own loops need) and unwinding assertions: when every
// check holds, no loop runs longer and nothing was left out, so that is the
// proof. A timeout stands, since the full unrolling contains the short one.
// Anything else (a finding, a loop that needs more rounds) is answered by
// the full run, so findings read the same. The rounds of the short pass, or
// 0 for none: not for a reachability program, a program without a loop from
// the source, or one whose loops of known length need more. unwind is
// pork's --unwind, proverUnwind the rounds of the full run.
inline unsigned shortPassRounds(std::string_view program, unsigned unwind, unsigned proverUnwind) {
  if (program.starts_with("#define PORK_REACH_")) return 0;
  if (program.find("unsigned long pork_ln") == std::string_view::npos) return 0;
  constexpr std::string_view cap = "#define PORK_CAP ";
  std::size_t at = program.find(cap);
  if (at == std::string_view::npos) return 0;
  unsigned n = 0;
  for (std::size_t i = at + cap.size(); i < program.size() && program[i] >= '0' && program[i] <= '9'; ++i)
    n = n * 10 + static_cast<unsigned>(program[i] - '0');
  unsigned rounds = n + 1;
  unsigned known = programRounds(program);
  unsigned full = proverUnwind > known ? proverUnwind : known;
  if (n == 0 || rounds >= full || known > (rounds > unwind + 1 ? rounds : unwind + 1)) return 0;
  return rounds;
}

struct ProofFailure {
  std::string description;      // "arithmetic overflow on signed + in a + b"
  std::string file;             // i C++-källan (översättningen bär #line)
  unsigned line = 0;
  std::string missingFunction;  // C-namn på en funktion utan kropp (= kontrakt saknas)

  std::string modelInputs{};
  bool proverUnwind = false;  // Prover fallback, not the source loop's checked counter.

  bool operator==(const ProofFailure&) const = default;
};

// SLV-150: one check of a proof program, as the prover sees it before it
// proves anything: what it is about ("index", "overflow", "division by zero",
// "shift", "pointer", "conversion", "NaN", or "assertion" for a check the
// translation wrote, with its text), where it is in the C++ source and the C
// function it is in.
struct ProgramCheck {
  std::string kind;
  std::string description;
  unsigned line = 0;
  std::string function;

  bool operator==(const ProgramCheck&) const = default;
};

// Bevisaren kunde inte svara. En timeout är ett svar om programmet ("för
// svårt med den här tidsgränsen") och får sparas; övriga fel (cbmc saknas,
// kraschade) gäller körningen.
struct ProverError {
  std::string message;
  bool timedOut = false;
  // SLV-90: lösaren gav upp vid så många konflikter per anrop (0 = inte det).
  // Sparas i cachen med gränsen, som en timeout.
  unsigned gaveUpAt = 0;
  // SLV-99: minnet tog slut vid den här gränsen i MB (0 = inte det). Sparas i
  // cachen med gränsen, som en timeout.
  unsigned outOfMemoryAt = 0;
  // SLV-100: programmet hör till en funktion som --silver-function inte valde,
  // och inget sparat svar fanns. Inget svar, och inget försök.
  bool notRun = false;
  // What ended the run, as data, so that no one reads it from `message`:
  // the tool that ran, and with timedOut the limit it was stopped at, the
  // prover's time limit (--silver-timeout) or the function's budget
  // (--silver-budget), in seconds (0 = not known).
  std::string tool{};
  unsigned timeoutSeconds = 0;
  unsigned budgetSeconds = 0;

  bool operator==(const ProverError&) const = default;
};

using ProofResult = std::expected<std::vector<ProofFailure>, ProverError>;

// SLV-99: bevisaren hann inte svara inom en gräns (tid, minne, konflikter).
// Inget fynd: med högre gränser kan svaret komma.
inline bool hitLimit(const ProverError& e) { return e.timedOut || e.gaveUpAt != 0 || e.outOfMemoryAt != 0; }

// Utgående port: bevisare för Silver. Får ett C-program med ingången
// pork_harness() och svarar med de egenskaper som inte gick att bevisa
// (tomt = bevisat). prove() anropas från flera trådar samtidigt (Silver kör
// funktionerna parallellt).
// SLV-2: the line a translated program starts with when plain char is
// unsigned for the target (-funsigned-char, Arm). The C keeps `char`, and
// each prover and compiler is told to take it as unsigned.
inline constexpr const char* kCharUnsignedMarker = "#define PORK_CHAR_UNSIGNED 1\n";
inline bool charUnsigned(const std::string& program) {
  return program.find(kCharUnsignedMarker) != std::string::npos;
}

class IProver {
 public:
  virtual ~IProver() = default;
  virtual ProofResult prove(const std::string& program) = 0;

  // Allt utöver programmet som påverkar svaret (version, flaggor, kontrakt).
  // Samma program och konfiguration => samma svar (se CachingProver).
  // Tidsgränsen ingår inte: den avgör bara om ett svar hinner komma.
  virtual std::string configuration() const = 0;

  // Tidsgränsen per bevis i sekunder, 0 = ingen. CachingProver återanvänder en
  // sparad timeout bara om den nya gränsen inte är större.
  virtual unsigned timeoutSeconds() const { return 0; }

  // SLV-90: högst så många konflikter per anrop till lösaren, 0 = ingen gräns.
  // Ingår inte i configuration(); CachingProver återanvänder ett sparat "gav
  // upp" bara om den nya gränsen inte är större.
  virtual unsigned conflictLimit() const { return 0; }

  // SLV-99: minnesgränsen per bevis i MB, 0 = ingen. Ingår inte i
  // configuration(); CachingProver återanvänder ett sparat "slut på minne"
  // bara om den nya gränsen inte är större.
  virtual unsigned memoryLimitMB() const { return 0; }

  // SLV-100: ett sparat svar för programmet utan att bevisaren körs, vilket
  // svar som helst (också en timeout vid en lägre gräns); nullopt = inget.
  virtual std::optional<ProofResult> saved(const std::string& program) {
    (void)program;
    return std::nullopt;
  }

  // En anmärkning om hur svaret för programmet kom till, när det inte
  // kom som vanligt ("cadical crashed (SIGABRT), proved with minisat"); tom
  // annars. Gäller den senaste prove() för programmet. Ett svar med en
  // anmärkning sparas inte i cachen.
  virtual std::string noteFor(const std::string& program) const {
    (void)program;
    return {};
  }

  // SLV-252: an upper bound on the rounds of the run that proved the
  // program (no failure), with unwinding assertions, so that no recursion
  // in it is deeper; 0 when this prover can prove without unwinding (it
  // gives no depth). Read after prove() for the same program.
  virtual unsigned proofRounds(const std::string& program) const {
    (void)program;
    return 0;
  }

  // SLV-150: the checks the program holds, without proving any of them, for
  // a function the prover gave no answer for. nullopt: this prover cannot
  // list them.
  virtual std::optional<std::vector<ProgramCheck>> checks(const std::string& program) {
    (void)program;
    return std::nullopt;
  }
};

// Utgående port: vart beskeden tar vägen.
class IReport {
 public:
  virtual ~IReport() = default;
  // Anropas en gång per funktion, i ordningen fil, rad, kolumn, namn.
  virtual void function(const FunctionFacts& f, const Verdict& v) = 0;
  // Ett krav som inte håller: märkt pork::stone men inte Stone, eller ett
  // PORK_DEPENDS-krav som inte håller (BRZ-6). Anropas efter alla function().
  virtual void violation(const FunctionFacts& f, const Verdict& v) = 0;
  // Ett PORK_DEPENDS utanför varje funktionskropp (BRZ-6). Efter violation().
  virtual void strayRequirement(const StrayRequirement& s) = 0;
  // En varning (BRZ-7). Efter alla function(), före violation().
  virtual void warning(const Warning& w) = 0;
  // A hint about the code, not about its safety (`note:`, a help entry).
  // After the warnings.
  virtual void note(const Warning& n) { (void)n; }
  // En varning utan plats i källan (trust-filen, STN-4).
  virtual void notice(const std::string&) {}
  // SLV-89: funktionerna (namn, en gång var) som inte fick något svar inom
  // gränserna. Anropas sist, bara om det finns några.
  virtual void noAnswer(const std::vector<std::string>& names) { (void)names; }
  // How far the run has come (`analysing a.cpp`, 3 of 9). Called from
  // several threads; nothing in the verdicts depends on it.
  virtual void progress(const std::string& what, std::size_t done, std::size_t total) {
    (void)what, (void)done, (void)total;
  }
  // A function's first safety proof in Silver has its answer (not its
  // verdict), as it finishes, before any function(). Called from several
  // threads.
  virtual void proofFinished(const FunctionFacts& f, const ProofResult& answer) { (void)f, (void)answer; }
  virtual void error(const std::string& message) = 0;
};

}  // namespace pork
