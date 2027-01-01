#pragma once

#include "Ports.hpp"

#include <algorithm>

#include <atomic>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pork {

// Bevisare: kör CBMC som egen process på det genererade C-programmet plus
// kontraktsfilerna, och läser resultatet (--json-ui).
//
// Kontroller: signed overflow, division med noll (heltal och flyttal),
// odefinierade skift, flyttals-overflow och NaN, alla assert i programmet
// (förvillkor, flyttal -> heltal), deref av null och att loopar tar slut
// inom `unwind` varv.
//
// prove() får anropas från flera trådar. Tidsgränsen hålls genom polling
// (inte SIGALRM, som delas av hela processen), och varje cbmc-process får
// en minnesgräns (RLIMIT_AS).
class CbmcProver : public IProver {
 public:
  struct Options {
    std::string cbmc = "cbmc";            // programnamn eller sökväg
    std::vector<std::string> contracts;   // C-filer med kontrakt för betrodda funktioner
    std::vector<std::string> includeDirs;  // -I för kontrakten (pork_contracts.h)
    unsigned unwind = 64;                 // porks --unwind: gränsen i fyndets text
    // SLV-86: varv som bevisaren rullar ut, 0 = unwind. pork ger max(--unwind,
    // N + G) + 1, så att porks egna loopar (högst N + G varv) rullas ut helt;
    // källkodens loopar har egna räknare (SLV-81).
    unsigned rounds = 0;
    unsigned proverUnwind() const { return rounds != 0 ? rounds : unwind; }
    bool strict = false;                  // --silver-strict: även unsigned-omslag
    unsigned timeoutSeconds = 120;
    unsigned memoryLimitMB = 4096;        // per cbmc-process, 0 = ingen gräns
    std::string keepDir;                  // spara genererad C här (felsökning), "" = nej
    // minisat (inbyggd), en SMT-lösare cbmc känner (z3, cvc5, bitwuzla, ...)
    // eller en extern SAT-lösare som läser DIMACS (cadical, programnamn/sökväg).
    std::string solver = "minisat";
    bool counterexample = false;
    // SLV-90: --silver-conflicts, högst så många konflikter per anrop till
    // cadical (`cadical -c N` via ett skript som --external-sat-solver). 0 = ingen.
    unsigned conflicts = 0;
    // Sökpasset (--silver-hunt): > 0 = rulla ut så många varv med
    // --no-unwinding-assertions i stället för beviset. Banor som når gränsen
    // tas bort, så varje fynd är en verklig körning; inget fynd säger
    // ingenting. Porks rounds-markör gäller inte: också loopar med känt
    // antal varv kapas. Sätt högst porks --unwind, så att varvräknarna
    // (SLV-81) aldrig når sin gräns i passet (HuntFirstProver).
    unsigned hunt = 0;
    bool diamondBitwuzla = false;
    // --diamond-bitwuzla: every other PORK_EQUIVALENT equality query to Bitwuzla first (DIA-4).
    bool diamondEquality = false;
    bool portfolio = false;  // retry a timed-out proof with MiniSAT without preprocessing
    // The portfolio's model B try (a sequence of any size, PORK_VECTOR_B):
    // z3 first, for at most kVectorBZ3Seconds; no answer goes on to SAT.
    bool vectorBZ3 = false;
  };
  // A program in model B is a malloc of a symbolic size and writes at a
  // symbolic index, which bit-blasting makes millions of clauses (11 to 42
  // s with MiniSAT for a one-line write loop) and z3's array theory answers
  // in well under a second.
  static constexpr unsigned kVectorBZ3Seconds = 3;

  explicit CbmcProver(Options options);

  // cbmc-flaggorna för en lösare.
  static std::vector<std::string> solverFlags(const std::string& solver);

  // SLV-89: the reason for a property an SMT solver left undecided (status
  // ERROR), from the end of cbmc's stderr, which carries the solver's
  // message: the solver by name, and for a sort clash between a bit-vector
  // and a floating-point value, that cbmc's SMT output is the limit.
  // Empty for the SAT solvers, whose ERROR keeps the generic reason.
  static std::string smtSolverError(const std::string& solver, std::string_view stderrTail);

  // cbmc:s JSON utan "trace"-arrayerna. Ett motexempel i ett stort program kan
  // ha tiotusentals steg per underkänd egenskap (över 100 MB text), och som
  // JSON-träd tar det mångdubbelt mer minne. Spåren behövs bara för
  // `counterexample`. Texten i strängar lämnas orörd.
  static std::string withoutTraces(std::string_view json);

  // SLV-52: the self-tests and oracles (not isProofProgram), where a FAILURE
  // is the answer, run without --json-ui: there cbmc writes a trace for every
  // failed property, which for an input of two 64 KiB arrays is hundreds of
  // MB and most of the run. This turns cbmc's plain output (stdout, and the
  // errors it writes on stderr) into the JSON that interpret reads.
  static std::string plainToJson(std::string_view out, std::string_view err);

  ProofResult prove(const std::string& program) override;
  std::string configuration() const override;
  unsigned timeoutSeconds() const override { return options_.timeoutSeconds; }
  unsigned conflictLimit() const override { return options_.conflicts; }
  unsigned memoryLimitMB() const override { return options_.memoryLimitMB; }
  unsigned arithmeticQueries() const { return arithmeticQueries_.load(); }
  // DIA-4: PORK_EQUIVALENT equality queries tried with Bitwuzla, and those it answered.
  unsigned equalityQueries() const { return equalityQueries_.load(); }
  unsigned equalityAnswers() const { return equalityAnswers_.load(); }
  unsigned retries() const { return retries_.load(); }
  unsigned retryAnswers() const { return retryAnswers_.load(); }
  // Model B programs tried with z3 first, and those it answered.
  unsigned vectorBQueries() const { return vectorBQueries_.load(); }
  unsigned vectorBAnswers() const { return vectorBAnswers_.load(); }
  unsigned huntRounds() const { return options_.hunt; }
  std::string noteFor(const std::string& program) const override;
  // A short pass runs fewer rounds than the full run, so the full run's
  // rounds bound both; the hunt mode proves nothing.
  unsigned proofRounds(const std::string& program) const override {
    return options_.hunt != 0 ? 0 : std::max(options_.proverUnwind(), programRounds(program));
  }
  std::optional<std::vector<ProgramCheck>> checks(const std::string& program) override;

  // SLV-150: the checks in cbmc's `--show-properties --json-ui` output.
  static std::vector<ProgramCheck> parseChecks(std::string_view json);

  // cbmc:s JSON-svar (utan spår om inte counterexample) och slutkod. `reach`:
  // ett nåbarhetsprogram (SLV-52), där ett svar som slutar vid
  // konfliktgränsen aldrig räknas (en markör som inte nåtts är okänd).
  static ProofResult interpret(const std::string& json, int rc, const Options& options, bool reach);

 private:
  // Ett försök med lösaren (solver) eller cbmc:s inbyggda minisat. crash:
  // varför försöket inte gav något svar som gäller (lösaren eller cbmc
  // kraschade); tomt om svaret gäller.
  struct Attempt {
    ProofResult result;
    std::string crash;
    std::string detail{};  // de sista raderna på stderr, för felmeddelanden
  };
  // SLV-144: objectBits != 0 gives cbmc --object-bits objectBits (more
  // addressed objects; the same checks).
  // rounds != 0: unwind so many rounds instead (the short pass).
  // arraysUf: SLV-59, a program with a huge input, proved with
  // --arrays-uf-always and the built-in solver.
  Attempt attempt(const std::string& program, const std::string& sourcePath, bool solver, unsigned objectBits = 0,
                  unsigned rounds = 0, bool arraysUf = false);
  // attempt, and once more with more object bits when cbmc answers that
  // the program has too many addressed objects.
  Attempt attemptAll(const std::string& program, const std::string& sourcePath, bool solver, unsigned rounds = 0,
                     bool arraysUf = false);
  // SLV-59: whether program is proved first with arraysUf.
  bool hugeInput(const std::string& program) const;
  // SLV-81: the rounds of the short pass for program, 0 = none.
  unsigned shortRounds(const std::string& program) const;
  bool externalSolver() const;

  // prove, with the text that is written for cbmc (sourceAliases).

  ProofResult proveWritten(const std::string& program, const std::string& text);

  ProofResult finish(const std::string& program, const std::string& path, ProofResult result);
  std::atomic<unsigned> arithmeticQueries_{0}, retries_{0}, retryAnswers_{0}, equalityQueries_{0}, equalityAnswers_{0};
  std::atomic<unsigned> vectorBQueries_{0}, vectorBAnswers_{0};
  Options options_;
  mutable std::mutex notesMutex_;
  std::map<std::string, std::string> notes_;  // program -> anmärkning
  std::vector<std::string> solverFlags_;
  std::atomic<unsigned> count_ = 0;  // --keep-c-filer; prove() körs från flera trådar
  mutable std::once_flag configured_;
  mutable std::string configuration_;  // cbmc --version + inställningar, beräknas en gång
};

}  // namespace pork
