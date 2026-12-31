#pragma once

#include "Ports.hpp"

#include <llvm/ADT/ArrayRef.h>
#include <llvm/ADT/SmallString.h>
#include <llvm/ADT/StringRef.h>

#include <atomic>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pork::process {

// Gemensamt för bevisarna som körs som egna processer (cbmc, esbmc).

// Tar bort en temporärfil när den går ur räckvidd (om inte keep).
struct TempFile {
  llvm::SmallString<128> path;
  bool keep = false;
  int slot = -1;  // i registret som tas bort vid Ctrl-C/SIGTERM (makeTemp)
  TempFile() = default;
  TempFile(const TempFile&) = delete;
  TempFile& operator=(const TempFile&) = delete;
  ~TempFile();
};

std::expected<void, std::string> makeTemp(TempFile& t, const char* suffix);

// Skriver programmet till en temporärfil, eller till keepDir/silver_<n>.c
// (--keep-c) där n räknas upp av counter.
std::expected<void, ProverError> writeProgram(TempFile& source, const std::string& program,
                                              const std::string& keepDir, std::atomic<unsigned>& counter);

// Första raden av `program --version` (slutkod 0, stdin /dev/null, högst 10 s).
// Annars en text som är unik för körningen, så att cachen inte delar svar
// mellan okända versioner.
std::string versionOf(const std::string& program);

// Stdout och stderr i egna filer, stderr efter stdout. En lösare eller
// ett barn som skriver på stderr hamnar då inte mitt i en rad som tolkas.
// nullopt om stdout inte gick att läsa.
std::optional<std::string> readOutputs(const TempFile& out, const TempFile& err);

// Kontraktsfilerna och allt de inkluderar (rekursivt, `#include "x"` och
// `<x>` som finns i filens katalog eller i includeDirs), som text för
// `IProver::configuration()`: en ändrad header ger en ny nyckel (PR1,
// granskning 2026-12-04). En fil som inte går att läsa står som "unreadable".
std::string contractSources(const std::vector<std::string>& contracts, const std::vector<std::string>& includeDirs);

struct Limits {
  unsigned timeoutSeconds = 120;  // 0 = ingen
  // Soft RLIMIT_DATA (and RLIMIT_RSS) per process, 0 = none: set by prlimit
  // for the program it starts, or by ExecuteNoWait when there is no prlimit.
  // Per process: cbmc and an external solver may each take the limit.
  unsigned memoryLimitMB = 4096;
  // What the run proves, for the time log (PORK_PROOF_TIMES): the C name of
  // the function, empty when not known.
  std::string label = {};
};

// Kör `program` med argv `args` (args[0] = programnamnet) och väntar med
// polling, så att flera trådar kan ha var sin process med var sin tidsgräns
// (inte SIGALRM, som delas av hela processen). Returnerar slutkoden.
//
// Processen startas via setsid(1) och blir ledare för en egen processgrupp.
// Lösare som bevisaren startar själv hamnar i samma grupp. När bevisaren har
// avslutats, hur det än gick (klar, timeout, slut på minne), dödas hela
// gruppen: annars kan en lösare bli föräldralös och fortsätta räkna.
//
// Processen får en egen tom katalog som TMPDIR (och TMP, TEMP). Katalogen
// tas bort med allt innehåll när run returnerar, efter att gruppen dödats:
// lösarfiler blir inte kvar i /tmp när en körning når tidsgränsen.
//
// `name` används i felmeddelanden ("cbmc timed out after ...").
//
// Avbrott: finns en CancelScope i den anropande tråden och sätts dess flagga
// (av en annan tråd), dödas gruppen inom en pollningsperiod och run returnerar
// ett fel "<name> cancelled" (inte timedOut, så det sparas inte i cachen).
// The label of a proof program for the time log: the C name of the
// function the harness calls, after the kind of proof from the defines
// before the program ("reach ", "unrolled ", "model-B ", "wide " for the
// second proof with a larger bound, "try-pre ") or "self-test " (its
// __sat), or empty.
std::string proofLabel(std::string_view program);

// How a run ended, as a type. A caller that must tell an interruption
// from a tool failure reads this, not the wording of an error message.
enum class Ending {
  exited,           // the program ended by itself; exitCode is its exit code
  crashed,          // ended by a signal, or could not be waited for
  timedOut,         // killed at Limits::timeoutSeconds of CPU time (or four times it of wall time)
  budgetExhausted,  // killed, or not started, at the end of the ProofBudget
  cancelled,        // killed, or not started, by a CancelScope
  notStarted,       // could not be executed
};

struct Outcome {
  Ending ending = Ending::notStarted;
  int exitCode = 0;     // meaningful for exited only
  std::string message;  // for a person; empty for exited
};

// As run() below, with the ending as a type.
Outcome runProcess(llvm::StringRef name, llvm::StringRef program, llvm::ArrayRef<llvm::StringRef> args,
                   llvm::ArrayRef<std::optional<llvm::StringRef>> redirects, Limits limits);

std::expected<int, ProverError> run(llvm::StringRef name, llvm::StringRef program,
                                    llvm::ArrayRef<llvm::StringRef> args,
                                    llvm::ArrayRef<std::optional<llvm::StringRef>> redirects, Limits limits);

// Gör `flag` till avbrottsflagga för process::run i den här tråden så länge
// objektet finns (för bevisare som körs samtidigt, där den ena avbryter den
// andra: --silver-eva-order=race).
class CancelScope {
 public:
  explicit CancelScope(const std::atomic<bool>& flag);
  ~CancelScope();
  CancelScope(const CancelScope&) = delete;
  CancelScope& operator=(const CancelScope&) = delete;

 private:
  const std::atomic<bool>* previous_;
};

}  // namespace pork::process
