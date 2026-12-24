#pragma once

#include "ProverProcess.hpp"

#include <llvm/ADT/StringRef.h>

#include <optional>
#include <string>
#include <vector>

// A standalone proof question to ESBMC's C++ frontend, and its answer as
// types. Nothing here decides a verdict: the caller reads Result::status.
//
// One question is a series of runs of the tool on the same program:
//
//   safety          every check of the tool holds for every admitted input
//   input witness   an admitted input exists (only when the program has the
//                   hook PORK_CPP_INPUT_WITNESS)
//   return witness  one per required return path: an execution reaches it
//
// The answer is a proof only when the safety run is a complete safety proof
// and every witness run is a verified witness. A run of the tool that ends
// well, or the text VERIFICATION SUCCESSFUL, is not enough for either:
// classify() below states what is.
namespace pork::esbmc_cpp {

enum class QueryKind { safety, inputWitness, returnWitness };

// What one run of the tool showed.
enum class AnswerClass {
  // Safety run: the tool analysed the submitted program from the entry of
  // this question, ended with exit code 0 and one final status, listed
  // every property as passed, and the list holds this question's own
  // marker and every property the question expects.
  safetyProof,
  // Witness run: the tool ended with exit code 1 and one final status,
  // and the only violated property is this question's marker at the place
  // where the adapter put it.
  verifiedWitness,
  // Safety run: a property of the program is reported as violated. Not
  // confirmed against the source: the model may admit more than the
  // program does.
  suspectedFinding,
  // The model did not cover the program: an unwinding bound was reached,
  // or a called function has no body.
  modelLimit,
  // Witness run: the tool found no execution that reaches the marker, or
  // never reached it itself.
  missingWitness,
  // No usable answer: the tool is missing, crashed, reported an error,
  // gave no, several or contradicting final statuses, an incomplete or
  // inconsistent list of properties, an answer about another program or
  // another question, or something this adapter does not recognise.
  toolError,
  // The run was stopped: time limit, function budget, memory limit or a
  // cancellation by another worker.
  interrupted,
};

enum class Interruption { none, timeout, budget, memory, cancelled };

// The answer to the whole question.
enum class Status { proved, suspectedFinding, modelLimit, missingWitness, toolError, interrupted };

const char* name(QueryKind kind);
const char* name(AnswerClass cls);
const char* name(Status status);
const char* name(Interruption interruption);

// One row of the tool's list of properties.
struct Property {
  enum class State { passed, failed, notChecked, unknown };
  State state = State::unknown;
  std::string id;           // "checked.division-by-zero.1"
  std::string file;         // the heading the row stands under
  std::string function;     // "" for a property outside a function
  unsigned line = 0;
  std::string description;  // "division by zero", or the text of an assertion

  bool operator==(const Property&) const = default;
};

struct Query {
  // A complete C++ translation unit that defines `extern "C" int <entry>()`.
  // The entry calls the function under proof once with unconstrained
  // inputs, narrowed only by assumptions in the program.
  std::string program;
  std::string entry = "pork_cpp_probe";
  // Further flags for the tool. Only -I, -D, --include-file (each with its
  // argument) and --unsigned-overflow-check are accepted; any other flag
  // makes the answer a tool error before the tool is run.
  std::vector<std::string> flags;
  unsigned unwind = 1;
  // Required return paths, 1 to 8. With `pathVariable` the program sets
  // that file-scope integer to k before return k, and witness k is an
  // execution that ends with it equal to k. Without it there is one
  // witness: an execution that returns from the entry.
  unsigned returns = 1;
  std::string pathVariable;
  // Defined as PORK_WITNESS_BOUND (unsigned long) in witness runs only,
  // for programs that bound their initial sizes there.
  std::optional<unsigned long> witnessBound;
  // Texts of assertions in the program that the safety run must list as
  // passed, besides the adapter's own marker. One that the tool does not
  // list (unreachable, or removed) makes the answer incomplete.
  std::vector<std::string> expectedAssertions;

  // 16 hex digits over everything above. Part of every marker, so that an
  // answer to another question is not taken for the answer to this one.
  std::string identity() const;
  // The program has the input hook: a statement `PORK_CPP_INPUT_WITNESS;`
  // after its assumptions about the inputs and before the call.
  bool hasInputHook() const;
};

struct Options {
  std::string esbmc = "esbmc";  // program name or path
  std::string solver = "bitwuzla";
  // Per run, 0 = none. The time of the whole question is the ProofBudget
  // of the calling thread, or one of `timeoutSeconds` when there is none:
  // safety and witnesses share it.
  unsigned timeoutSeconds = 0;
  unsigned memoryLimitMB = 0;
};

// What a run was asked, for classify().
struct Expectation {
  QueryKind kind = QueryKind::safety;
  unsigned index = 0;          // return path, 1-based; 0 otherwise
  std::string sourcePath;      // the file the tool was given
  std::string function;        // the entry the adapter generated
  std::string marker;          // the text of the adapter's assertion
  std::vector<std::string> expectedAssertions;  // safety only
  unsigned memoryLimitMB = 0;
};

struct Answer {
  QueryKind kind = QueryKind::safety;
  unsigned index = 0;
  AnswerClass cls = AnswerClass::toolError;
  Interruption interruption = Interruption::none;
  std::string detail;               // one line for a person, never parsed
  std::vector<Property> findings;   // failed properties (suspectedFinding, modelLimit)
  unsigned passed = 0;              // properties listed as passed
  std::string toolVersion;          // the tool's own last line, "" if absent
};

struct Result {
  Status status = Status::toolError;
  std::string identity;
  // The run that decided a status other than proved.
  QueryKind decidedBy = QueryKind::safety;
  unsigned decidedIndex = 0;
  Interruption interruption = Interruption::none;
  std::string detail;
  std::vector<Property> findings;
  std::string toolVersion;
  std::vector<Answer> answers;  // every run made, in order

  bool proved() const { return status == Status::proved; }
};

// Pure. Classifies the output (stdout, then stderr) and the ending of one
// run against what was asked. Anything missing, contradicting, incomplete
// or unknown is a tool error, never a proof or a witness.
Answer classify(const Expectation& expectation, llvm::StringRef output, const process::Outcome& outcome);

// Runs the question: safety first, then the witnesses, stopping at the
// first run that is not a safety proof or a verified witness. Honours the
// ProofBudget and the CancelScope of the calling thread.
Result ask(const Query& query, const Options& options);

// The translation unit and the tool arguments of one run, for tests and
// for a cache key. `sourcePath` is where the unit will be written.
struct Prepared {
  std::string unit;
  std::vector<std::string> arguments;  // without the program name
  Expectation expectation;
};
std::optional<Prepared> prepare(const Query& query, const Options& options, QueryKind kind, unsigned index,
                                const std::string& sourcePath, std::string* problem = nullptr);

}  // namespace pork::esbmc_cpp
