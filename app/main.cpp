// Kompositionsrot: kopplar ihop clang-adaptern, kärnan och textrapporten.
//
//   pork a.cpp b.cpp -- -std=c++23
//   pork -p build/ src/*.cpp            (med compile_commands.json)
//   pork --trust trusted.txt ...        (betrodda funktioner utöver den inbyggda std-trust,
//                                        se TrustFile.hpp; --no-std-trust, --print-std-trust)
//   pork --silver ...                   (pröva Stone-funktioner för Silver med CBMC)
//   pork --silver --silver-prover=esbmc (samma med ESBMC, bitwuzla som standard)
//   pork --silver --silver-eva          (Frama-C/Eva först, cbmc/esbmc för resten)
//
// Exit: 0 ok, 1 pork::stone-krav brutet, 2 analysen kunde inte köras.

#include <csignal>
#include "Analyse.hpp"
#include "Config.hpp"
#include "SilverRace.hpp"
#include "CachingProver.hpp"
#include "CbmcProver.hpp"
#include "EsbmcProver.hpp"
#include "CppProbeRunner.hpp"
#include "CppProofCache.hpp"
#include "CppQuery.hpp"
#include "CompileCheckProver.hpp"
#include "FuzzReachProver.hpp"
#include "HuntFirstProver.hpp"
#include "GpuHuntProver.hpp"
#include "Prepass.hpp"
#include "WithEvaProver.hpp"
#include "EvaProver.hpp"
#include "ClangFactsSource.hpp"
#include "ContractFiles.hpp"
#include "ContractReadings.hpp"
#include "ContractSymbols.hpp"
#include "PositionMode.hpp"
#include "Help.hpp"
#include "TextReport.hpp"
#include "ShieldRun.hpp"
#include "Receipt.hpp"
#include "TrustFile.hpp"

#include <clang/Basic/Version.h>
#include <fstream>
#include <clang/Tooling/CommonOptionsParser.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/Object/Archive.h>
#include <llvm/Object/Binary.h>
#include <llvm/Object/ELFObjectFile.h>
#include <llvm/Object/SymbolicFile.h>
#include <llvm/Support/FileUtilities.h>
#include <llvm/Support/Program.h>
#include <llvm/Support/CommandLine.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/Path.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/SHA256.h>
#include <llvm/Support/raw_ostream.h>

#include <algorithm>
#include <charconv>
#include <sstream>
#include <array>
#include <expected>
#include <format>
#include <cstdlib>
#include <string_view>
#include <iostream>
#include <limits>
#include <set>
#include <map>
#include <optional>
#include <memory>
#include <thread>

#include <unistd.h>

namespace {
llvm::cl::OptionCategory category("pork options");
llvm::cl::opt<std::string> configFile(
    "config", llvm::cl::value_desc("file"),
    llvm::cl::desc("Use only this TOML file for defaults (normally user config.toml then ./pork.toml)"),
    llvm::cl::cat(category));
llvm::cl::opt<bool> noConfig(
    "no-config", llvm::cl::desc("Ignore user and project TOML files"), llvm::cl::cat(category));
llvm::cl::list<std::string> trustFiles(
    "trust", llvm::cl::desc("File with trusted function names, one per line (repeatable; added to the built-in std trust)"),
    llvm::cl::value_desc("file"), llvm::cl::cat(category));
llvm::cl::opt<bool> noStdTrust(
    "no-std-trust", llvm::cl::desc("Do not use the built-in std trust list (only the --trust files apply)"),
    llvm::cl::cat(category));
llvm::cl::opt<std::string> assumeFields(
    "assume-fields",
    llvm::cl::desc("all: assume 'fields C' (STN-180) for every class, as a trust file line would for C (for measuring)"),
    llvm::cl::value_desc("all"), llvm::cl::cat(category));
llvm::cl::opt<std::string> dumpLoanSummary(
    "dump-loan-summary",
    llvm::cl::desc("Print the final loan summary of the function with this name (or qualified name), and of the "
                   "lambdas written in it, to stderr: writes with what they keep, loans returned and stored, "
                   "emptiness. For debugging and review; changes no verdict"),
    llvm::cl::value_desc("function"), llvm::cl::cat(category));
llvm::cl::opt<bool> printStdTrust(
    "print-std-trust", llvm::cl::desc("Print the built-in std trust list and exit"),
    llvm::cl::cat(category));
llvm::cl::opt<bool> diamondOpt(
    "diamond", llvm::cl::desc("Prove replacement of a PORK_EQUIVALENT reference (implies --gold)"),
    llvm::cl::cat(category));
llvm::cl::opt<bool> allOpt(
    "all", llvm::cl::desc("Try every applicable level per function up to Diamond (alias for --diamond, needs cbmc)"),
    llvm::cl::cat(category));
llvm::cl::opt<bool> goldOpt(
    "gold", llvm::cl::desc("Check whether a proved PORK_POST restricts outputs (implies --silver)"),
    llvm::cl::cat(category));
llvm::cl::opt<bool> silverOpt(
    "silver", llvm::cl::desc("Prove absence of run-time errors in Stone functions (needs cbmc)"),
    llvm::cl::cat(category));
llvm::cl::list<std::string> contractFiles(
    "contracts", llvm::cl::desc("C file with contracts for trusted functions (Silver)"),
    llvm::cl::value_desc("file.c"), llvm::cl::cat(category));
llvm::cl::opt<unsigned> unwind(
    "unwind", llvm::cl::desc("Loop unrolling steps, including the final test of a for or while loop (default 64)"),
    llvm::cl::init(64), llvm::cl::cat(category));
llvm::cl::opt<unsigned> maxArrayUnwind(
    "max-array-unwind",
    llvm::cl::desc("Largest derived loop count allowed to exceed --unwind (default 1024)"),
    llvm::cl::init(1024), llvm::cl::cat(category));
llvm::cl::opt<unsigned> vectorBound(
    "vector-bound", llvm::cl::desc("Largest std::vector size Silver considers (default 16)"),
    llvm::cl::init(16), llvm::cl::cat(category));
llvm::cl::opt<unsigned> vectorGrowth(
    "vector-growth",
    llvm::cl::desc("Elements a std::vector may grow beyond the largest input size (default 8)"),
    llvm::cl::init(8), llvm::cl::cat(category));
llvm::cl::opt<unsigned> silverBudget(
    "silver-budget", llvm::cl::desc("Active seconds per Silver function (auto: 3 times --silver-timeout, at least 30, 0 disables)"),
    llvm::cl::init(0), llvm::cl::cat(category));
llvm::cl::opt<unsigned> proverTimeout(
    "silver-timeout", llvm::cl::desc("CPU seconds per prover attempt, the prover's and its solvers' (default: from --silver-effort, quick 10)"),
    llvm::cl::init(120), llvm::cl::cat(category));
llvm::cl::opt<unsigned> stoneJobs(
    "jobs", llvm::cl::desc("Translation units analysed in parallel (default: cores, at most RAM / 2 GB)"),
    llvm::cl::init(0), llvm::cl::cat(category));
llvm::cl::opt<unsigned> silverJobs(
    "silver-jobs",
    llvm::cl::desc("cbmc runs in parallel (default: cores, at most 3/4 of RAM / --silver-memory)"),
    llvm::cl::init(0), llvm::cl::cat(category));
llvm::cl::opt<unsigned> silverMemory(
    "silver-memory", llvm::cl::desc("Memory limit per cbmc run in MB (default 4096, 0 = none)"),
    llvm::cl::init(4096), llvm::cl::cat(category));
llvm::cl::opt<std::string> silverCache(
    "silver-cache", llvm::cl::desc("Directory for saved Silver results (default ~/.cache/pork/silver)"),
    llvm::cl::value_desc("dir"), llvm::cl::cat(category));
llvm::cl::opt<bool> noSilverCache(
    "no-silver-cache",
    llvm::cl::desc("Prove everything again: read no saved result, save only proofs and findings "
                   "(for an untouched cache give --silver-cache an empty directory)"),
    llvm::cl::cat(category));
llvm::cl::opt<bool> silverSmallWitness(
    "silver-small-witness", llvm::cl::desc("Experimental CBMC probe with one vector element for precondition "
                                          "and reachability witnesses before the ordinary query"),
    llvm::cl::cat(category));
llvm::cl::list<std::string> racers(
    "silver-racers", llvm::cl::CommaSeparated, llvm::cl::desc("Experimental parallel Silver portfolio, e.g. minisat,cadical with optional esbmc-cpp observer "
                                             "or esbmc-cpp-native participant; plain Silver only, not with --gold, --diamond or --all"),
    llvm::cl::cat(category));
llvm::cl::opt<unsigned> firstSeconds("silver-first-timeout", llvm::cl::init(3),
    llvm::cl::desc("First portfolio round in seconds (default 3)"), llvm::cl::cat(category));
llvm::cl::opt<unsigned> retrySeconds("silver-retry-timeout", llvm::cl::init(30),
    llvm::cl::desc("Second portfolio round in seconds (default 30, explicit effort or timeout takes precedence unless set)"),
    llvm::cl::cat(category));
llvm::cl::opt<unsigned> retryGrowth("silver-retry-growth", llvm::cl::init(80),
    llvm::cl::desc("Second portfolio vector growth (default 80)"), llvm::cl::cat(category));
llvm::cl::opt<bool> silverAuto(
    "silver-auto", llvm::cl::desc("Use induction, solver retries and bound search (default for Silver with CBMC, disable with --silver-auto=false). "
                                 "Explicit options take precedence. Timeouts apply per attempt"),
    llvm::cl::cat(category));
llvm::cl::opt<bool> silverFindBound(
    "silver-find-bound", llvm::cl::desc("After a Silver timeout or conflict limit, test PORK_PROVED_FOR conditions "
                                        "(at most 6 candidates per function, 24 per run). Report suggestions and findings"),
    llvm::cl::cat(category));
llvm::cl::opt<unsigned> silverConflicts(
    "silver-conflicts",
    llvm::cl::desc("At most this many conflicts per solver call (cbmc with cadical only; 0 = no limit, default). "
                   "Findings before the limit are reported; otherwise the solver gave up"),
    llvm::cl::value_desc("n"), llvm::cl::init(0), llvm::cl::cat(category));
llvm::cl::opt<bool> silverSlow(
    "silver-slow", llvm::cl::desc("Retry functions whose saved result is a timeout"),
    llvm::cl::cat(category));
llvm::cl::opt<bool> cppProve(
    "silver-cpp-prove", llvm::cl::desc("Require both ordinary Silver and an ESBMC C++ integer proof"), llvm::cl::cat(category));
llvm::cl::opt<bool> cppObserver(
    "silver-cpp-observer", llvm::cl::desc("Run native ESBMC diagnostics separately after Silver"), llvm::cl::cat(category));
llvm::cl::opt<std::string> cppModel(
    "silver-cpp-model", llvm::cl::desc("Preinclude a local model header only in experimental C++ diagnostics"),
    llvm::cl::value_desc("file"), llvm::cl::cat(category));
llvm::cl::opt<bool> cppSlice(
    "silver-cpp-slice", llvm::cl::desc("Omit unreferenced sibling methods for selected C++ probes"), llvm::cl::cat(category));
llvm::cl::opt<std::string> silverProver(
    "silver-prover", llvm::cl::desc("Prover for Silver: cbmc or esbmc (default cbmc), esbmc-cpp for experimental diagnostics, esbmc-cpp-native for standalone int proofs"),
    llvm::cl::value_desc("name"), llvm::cl::init("cbmc"), llvm::cl::cat(category));
llvm::cl::opt<std::string> silverSolver(
    "silver-solver",
    llvm::cl::desc("Solver. cbmc: auto (default without conflict limits, prefer available Bitwuzla for PORK_EQUIVALENT with variable integer divisors "
                   "or unsigned products of two nonconstant operands, retry timeout with minisat-raw), cadical (first if installed), "
                   "minisat (built in, first otherwise), minisat-raw (no SAT preprocessing), another "
                   "DIMACS SAT solver, or an SMT solver: z3, cvc5, bitwuzla. Default and auto prefer Bitwuzla when installed "
                   "for Diamond equality with integer division or remainder by a non-power-of-two constant (every equality query "
                   "with --diamond-bitwuzla). esbmc: bitwuzla (default), z3, ..."),
    llvm::cl::value_desc("name"), llvm::cl::cat(category));
llvm::cl::opt<std::string> silverLoopGenerator(
    "silver-loop-generator", llvm::cl::init("off"),
    llvm::cl::desc("Search and store induction: off, builtin (default for CBMC), eldarica, golem or spacer"),
    llvm::cl::cat(category));
llvm::cl::opt<bool> diamondBitwuzlaOpt(
    "diamond-bitwuzla",
    llvm::cl::desc("Try every PORK_EQUIVALENT equality query with Bitwuzla first (CBMC, bitwuzla on PATH, where Bitwuzla is "
                   "already preferred for constant division); a Bitwuzla timeout or failure goes on to the usual SAT run"),
    llvm::cl::cat(category));
llvm::cl::opt<bool> silverViaEquivalentOpt(
    "silver-via-equivalent",
    llvm::cl::desc("A PORK_EQUIVALENT replacement whose own Silver proof is bounded is Silver for every length when its "
                   "loops are equal to the reference's by induction over rounds and their rounds and loop control are "
                   "proved free of run-time errors on their own (DIA-8): `silver (via PORK_EQUIVALENT(ref))`; on by "
                   "default, --silver-via-equivalent=false keeps the own proof's verdict"),
    llvm::cl::init(true), llvm::cl::cat(category));
llvm::cl::opt<bool> silverSliceInduction(
    "silver-slice-induction", llvm::cl::desc("Try root-only slice induction and arbitrary byte reads in vector model B"),
    llvm::cl::cat(category));
llvm::cl::opt<bool> allocationOpt(
    "allocation", llvm::cl::desc("Say for each Stone function whether it or its callees may allocate (STN-270)"),
    llvm::cl::cat(category));
llvm::cl::opt<bool> silverInductionStats(
    "silver-induction-stats", llvm::cl::desc("Show source loop matches and unrolled retries "
                                            "(automatic with experimental induction options)"),
    llvm::cl::cat(category));
llvm::cl::opt<bool> silverAccumulatorInduction(
    "silver-accumulator-induction",
    llvm::cl::desc("Try checked induction for fixed-trip integer accumulators (experimental)"),
    llvm::cl::cat(category));
llvm::cl::opt<std::string> silverGpu(
    "silver-gpu", llvm::cl::init("off"), llvm::cl::value_desc("off|hunt"),
    llvm::cl::desc("Experimental OpenCL counterexample search with CBMC replay (default off)"),
    llvm::cl::cat(category));
llvm::cl::opt<bool> silverStrict(
    "silver-strict",
    llvm::cl::desc("Silver also rejects unsigned wraparound and integer conversions that lose the value"),
    llvm::cl::cat(category));
llvm::cl::opt<bool> silverEva(
    "silver-eva",
    llvm::cl::desc("Try Frama-C/Eva (abstract interpretation) first; what Eva cannot prove goes to the prover "
                   "(experimental)"),
    llvm::cl::cat(category));
llvm::cl::opt<unsigned> silverEvaPrecision(
    "silver-eva-precision", llvm::cl::desc("Eva's -eva-precision (0-11, default 1)"), llvm::cl::init(1),
    llvm::cl::cat(category));
llvm::cl::opt<std::string> silverEvaOrder(
    "silver-eva-order",
    llvm::cl::desc("With --silver-eva: first (Eva, then the prover; default), after (the prover, then Eva when it "
                   "gave no answer) or race (both at once)"),
    llvm::cl::init("first"), llvm::cl::cat(category));
llvm::cl::opt<bool> silverFuzzReach(
    "silver-fuzz-reach",
    llvm::cl::desc("Run the reachability self-test (SLV-52) as a C program with random inputs first; markers it "
                   "does not reach go to the prover (experimental)"),
    llvm::cl::cat(category));
llvm::cl::opt<bool> silverCheckC(
    "silver-check-c",
    llvm::cl::desc("Compile every proof program with cc -fsyntax-only before it is proved; one that does not "
                   "compile is an error in pork (SLV-170; default on when cc is found)"),
    llvm::cl::cat(category));
llvm::cl::opt<std::string> silverPrepass(
    "silver-prepass", llvm::cl::desc("Experimental CBMC prepass: off, samples, interval or quick"),
    llvm::cl::init("off"), llvm::cl::cat(category));
llvm::cl::opt<unsigned> silverHunt(
    "silver-hunt",
    llvm::cl::desc("Search pass before Eva and the proof (cbmc): unwind this many iterations, loops with a known "
                   "count included, and report an error it finds; finding none says nothing (default 4, 0 = off)"),
    llvm::cl::init(4), llvm::cl::cat(category));
llvm::cl::opt<unsigned> silverHuntTimeout(
    "silver-hunt-timeout", llvm::cl::desc("Seconds the search pass may take per program (default 3)"),
    llvm::cl::init(3), llvm::cl::cat(category));
llvm::cl::opt<unsigned> silverEvaTimeout(
    "silver-eva-timeout",
    llvm::cl::desc("Seconds Eva may take per program before it goes to the other prover (default 10)"),
    llvm::cl::init(10), llvm::cl::cat(category));
llvm::cl::opt<std::string> silverEffort(
    "silver-effort",
    llvm::cl::desc("How hard Silver tries: quick (the default), normal or thorough. Sets --silver-timeout, Eva "
                   "(first) with --silver-eva-timeout, and the random reachability runs; an option given "
                   "explicitly wins. "
                   "Never changes --unwind or --vector-bound (experimental)"),
    llvm::cl::value_desc("level"), llvm::cl::cat(category));
llvm::cl::opt<bool> silverCounterexample(
    "silver-counterexample", llvm::cl::desc("Show scalar model inputs for Silver findings (CBMC)"),
    llvm::cl::cat(category));
llvm::cl::opt<std::string> loansOpt(
    "loans",
    llvm::cl::desc("Loan model (always on, Stone needs both it and the rules): enforce, or report "
                   "(same verdict, plus a line with the model's and the rules' verdicts)"),
    llvm::cl::init("enforce"), llvm::cl::cat(category));
llvm::cl::opt<std::string> summariesFile(
    "summaries",
    llvm::cl::desc("Extra or overriding std summaries for the loan model (format: core/LoanSummaries.hpp)"),
    llvm::cl::value_desc("file"), llvm::cl::cat(category));
llvm::cl::opt<std::string> stackUsageDir(
    "stack-usage",
    llvm::cl::desc("Bound the stack of each Silver function from the frame sizes that clang's -fstack-usage wrote "
                   "in .su files under <dir> (SLV-250 to SLV-253)"),
    llvm::cl::value_desc("dir"), llvm::cl::cat(category));
llvm::cl::opt<bool> heapOpt(
    "heap",
    llvm::cl::desc("Bound the heap bytes each call of a Silver function requests (SLV-258 to SLV-261); needs "
                   "--silver"),
    llvm::cl::cat(category));
llvm::cl::opt<std::string> stackSummaryFile(
    "stack-summary",
    llvm::cl::desc("Stack summary data added to summaries/stack.txt, overriding its lines (SLV-251); needs "
                   "--stack-usage"),
    llvm::cl::value_desc("file"), llvm::cl::cat(category));
llvm::cl::opt<std::string> stackLimitOpt(
    "stack-limit",
    llvm::cl::desc("A Silver function whose stack bound is over <bytes> (or K, M), or unknown, is not silver "
                   "(SLV-256); needs --stack-usage"),
    llvm::cl::value_desc("bytes"), llvm::cl::cat(category));
llvm::cl::opt<std::string> threadStackOpt(
    "thread-stack",
    llvm::cl::desc("The stack of a thread the program starts, for --stack-limit, by default 8M (SLV-257)"),
    llvm::cl::value_desc("bytes"), llvm::cl::cat(category));
llvm::cl::list<std::string> onlyDirs(
    "only", llvm::cl::desc("Report (and prove) only functions in files under <dir>; repeatable"),
    llvm::cl::value_desc("dir"), llvm::cl::cat(category));
llvm::cl::list<std::string> silverFunctions(
    "silver-function",
    llvm::cl::desc("Run the prover only for the function with this qualified name, as in the report (all overloads "
                   "and template instances), and for what its proof relies on; other functions get their saved "
                   "answer or 'not proved in this run'. Repeatable; needs --silver"),
    llvm::cl::value_desc("name"), llvm::cl::cat(category));
llvm::cl::opt<bool> flowOpt(
    "flow", llvm::cl::desc("Show the derived data flow of Stone functions (Bronze step 1, no verdict)"),
    llvm::cl::cat(category));
llvm::cl::opt<bool> stoneStrict(
    "stone-strict", llvm::cl::desc("Require explicit casts for potentially lossy implicit numeric conversions "
                                  "and pointer-to-bool conversions outside conditions (STN-19)"),
    llvm::cl::cat(category));
llvm::cl::opt<bool> noWarnings(
    "no-warnings", llvm::cl::desc("Do not warn about statements and conditions without effect (BRZ-7)"),
    llvm::cl::cat(category));
llvm::cl::opt<bool> compilerWarnings(
    "compiler-warnings",
    llvm::cl::desc("Show the compiler's own warnings from the project's flags (-Wall and the like), for debugging; "
                   "by default pork passes -w, as they are not pork's findings. Compile errors are always shown. "
                   "Not pork's warnings: see --no-warnings"),
    llvm::cl::cat(category));
llvm::cl::opt<std::string> verdictsOut(
    "verdicts-out", llvm::cl::value_desc("file"),
    llvm::cl::desc("Write each function's verdict with every assumption and its kind (trusted, io, bound, derived, "
                   "unknown), one JSON object per line, to this file (docs/verdicts.md); the report does not change"),
    llvm::cl::cat(category));
llvm::cl::opt<std::string> reasonsOut(
    "reasons-out", llvm::cl::value_desc("file"),
    llvm::cl::desc("Write every reason why each function is not Stone, one JSON object per line, to this file "
                   "(docs/reasons.md); the report and the verdicts do not change"),
    llvm::cl::cat(category));

llvm::cl::list<std::string> receiptFiles(
    "receipt", llvm::cl::value_desc("file"),
    llvm::cl::desc("Read a library's receipt (written with --receipt-out): a call of a function it names gets the "
                   "verdict it gives; the library file next to it shall match its SHA-256 (STN-228; repeatable)"),
    llvm::cl::cat(category));
llvm::cl::opt<std::string> receiptOut(
    "receipt-out", llvm::cl::value_desc("file"),
    llvm::cl::desc("Write the receipt of the exported functions, for the programs that link --receipt-library "
                   "(STN-228); the report does not change"),
    llvm::cl::cat(category));
llvm::cl::list<std::string> receiptHeaders(
    "receipt-header", llvm::cl::value_desc("file"),
    llvm::cl::desc("A public header of the --receipt-library, by its SHA-256: a program that reads the receipt "
                   "checks the header has not changed (STN-228; repeatable)"),
    llvm::cl::cat(category));
llvm::cl::opt<std::string> receiptLibrary(
    "receipt-library", llvm::cl::value_desc("file"),
    llvm::cl::desc("The library file (libx.a, libx.so) the receipt of --receipt-out is for, by its SHA-256"),
    llvm::cl::cat(category));

// STN-228: the functions an archive, object file or shared library defines
// with external linkage (a shared library's dynamic symbols too); an error
// for a file that is none of them.
std::expected<std::set<std::string>, std::string> definedSymbols(const std::string& path) {
  auto buffer = llvm::MemoryBuffer::getFile(path, /*IsText=*/false, /*RequiresNullTerminator=*/false);
  if (!buffer) return std::unexpected(buffer.getError().message());
  std::set<std::string> out;
  std::string problem;
  auto take = [&](const llvm::object::SymbolicFile& file) {
    for (const llvm::object::BasicSymbolRef& sym : file.symbols()) {
      llvm::Expected<uint32_t> flags = sym.getFlags();
      if (!flags) {
        problem = llvm::toString(flags.takeError());
        return;
      }
      if ((*flags & llvm::object::BasicSymbolRef::SF_Undefined) != 0 ||
          (*flags & llvm::object::BasicSymbolRef::SF_Global) == 0)
        continue;
      // A function, not data of the same name (`int f = 3;`): the symbol's
      // type in an object file (ELF STT_FUNC and STT_GNU_IFUNC), the
      // executable flag in LLVM bitcode, which has no type.
      if (const auto* object = llvm::dyn_cast<llvm::object::ObjectFile>(&file)) {
        llvm::Expected<llvm::object::SymbolRef::Type> type = llvm::object::SymbolRef(sym.getRawDataRefImpl(), object).getType();
        if (!type) {
          problem = llvm::toString(type.takeError());
          return;
        }
        if (*type != llvm::object::SymbolRef::ST_Function) continue;
      } else if ((*flags & llvm::object::BasicSymbolRef::SF_Executable) == 0) {
        continue;
      }
      std::string name;
      llvm::raw_string_ostream os(name);
      if (llvm::Error e = sym.printName(os)) {
        problem = llvm::toString(std::move(e));
        return;
      }
      out.insert(name);
    }
    if (const auto* elf = llvm::dyn_cast<llvm::object::ELFObjectFileBase>(&file))
      for (const llvm::object::ELFSymbolRef& sym : elf->getDynamicSymbolIterators()) {
        llvm::Expected<uint32_t> flags = sym.getFlags();
        llvm::Expected<llvm::StringRef> name = sym.getName();
        llvm::Expected<llvm::object::SymbolRef::Type> type = sym.getType();
        if (!flags || !name || !type) {
          if (!flags) llvm::consumeError(flags.takeError());
          if (!name) llvm::consumeError(name.takeError());
          if (!type) llvm::consumeError(type.takeError());
          continue;
        }
        if (*type != llvm::object::SymbolRef::ST_Function) continue;
        if ((*flags & llvm::object::BasicSymbolRef::SF_Undefined) == 0 &&
            (*flags & llvm::object::BasicSymbolRef::SF_Global) != 0)
          out.insert(name->str());
      }
  };
  llvm::LLVMContext context;
  llvm::Expected<std::unique_ptr<llvm::object::Binary>> binary =
      llvm::object::createBinary((*buffer)->getMemBufferRef(), &context);
  if (!binary) return std::unexpected(llvm::toString(binary.takeError()));
  if (auto* archive = llvm::dyn_cast<llvm::object::Archive>(binary->get())) {
    llvm::Error err = llvm::Error::success();
    for (const llvm::object::Archive::Child& child : archive->children(err)) {
      llvm::Expected<std::unique_ptr<llvm::object::Binary>> member = child.getAsBinary(&context);
      if (!member) return std::unexpected(llvm::toString(member.takeError()));
      if (const auto* file = llvm::dyn_cast<llvm::object::SymbolicFile>(member->get())) take(*file);
      if (!problem.empty()) return std::unexpected(problem);
    }
    if (err) return std::unexpected(llvm::toString(std::move(err)));
    return out;
  }
  if (const auto* file = llvm::dyn_cast<llvm::object::SymbolicFile>(binary->get())) {
    take(*file);
    if (!problem.empty()) return std::unexpected(problem);
    return out;
  }
  return std::unexpected(std::string("not an archive, object file or shared library"));
}

// STN-228: the SHA-256 of a file, in lower case hex.
std::optional<std::string> sha256Of(const std::string& path) {
  auto buffer = llvm::MemoryBuffer::getFile(path, /*IsText=*/false, /*RequiresNullTerminator=*/false);
  if (!buffer) return std::nullopt;
  llvm::SHA256 sha;
  sha.update(llvm::arrayRefFromStringRef((*buffer)->getBuffer()));
  std::array<uint8_t, 32> digest = sha.final();
  static const char* hex = "0123456789abcdef";
  std::string out;
  for (uint8_t b : digest) {
    out += hex[b >> 4];
    out += hex[b & 15];
  }
  return out;
}

// --receipt: each receipt, checked against the library file next to it.
std::expected<pork::Receipts, std::string> loadReceipts() {
  pork::Receipts out;
  for (const std::string& file : receiptFiles) {
    auto buffer = llvm::MemoryBuffer::getFile(file, /*IsText=*/true);
    if (!buffer) return std::unexpected("--receipt=" + file + ": cannot read the file");
    auto r = pork::parseReceipt((*buffer)->getBuffer());
    if (!r) return std::unexpected("--receipt=" + file + ": " + r.error());
    if (r->porkVersion != PORK_VERSION)
      return std::unexpected("--receipt=" + file + ": written by pork " + r->porkVersion + ", not " + PORK_VERSION +
                             ": write it again with this version");
    // STN-228: a relative `#line` path in a contract is the library's
    // source next to the receipt, where the client's findings point.
    for (auto& [usr, e] : r->entries)
      e.contract = pork::mapLinePaths(e.contract, "", [&](const std::string& path) {
        if (!llvm::sys::path::is_relative(path)) return path;
        llvm::SmallString<256> at(llvm::sys::path::parent_path(file));
        llvm::sys::path::append(at, path);
        llvm::sys::path::remove_dots(at, /*remove_dot_dot=*/true);
        return std::string(at);
      });
    llvm::SmallString<256> lib(llvm::sys::path::parent_path(file));
    llvm::sys::path::append(lib, r->library);
    std::optional<std::string> sha = sha256Of(std::string(lib));
    if (!sha)
      return std::unexpected("--receipt=" + file + ": the library " + std::string(lib) +
                             " it is for is not next to it");
    if (*sha != r->sha256)
      return std::unexpected("--receipt=" + file + ": " + std::string(lib) +
                             " is not the library the receipt was written for (its SHA-256 differs): write the receipt "
                             "again when the library is built");
    // the library's headers, the client compiles against them (STN-228)
    for (const auto& [name, hash] : r->headers) {
      llvm::SmallString<256> header(name);
      if (llvm::sys::path::is_relative(name)) {
        header = llvm::sys::path::parent_path(file);
        llvm::sys::path::append(header, name);
      }
      std::optional<std::string> h = sha256Of(std::string(header));
      if (!h)
        return std::unexpected("--receipt=" + file + ": the header " + std::string(header) + " it names is missing");
      if (*h != hash)
        return std::unexpected("--receipt=" + file + ": the header " + std::string(header) +
                               " has changed since the receipt was written (its SHA-256 differs): write the receipt "
                               "again");
    }
    out.all.push_back(std::move(*r));
  }
  return out;
}

// A path with symbolic links resolved, so that the '..' of a relative name
// means what it means to the file system; lexically when it does not exist.
llvm::SmallString<256> resolvedPath(llvm::StringRef path) {
  llvm::SmallString<256> out;
  if (!llvm::sys::fs::real_path(path, out)) return out;
  out = path;
  llvm::sys::fs::make_absolute(out);
  llvm::sys::path::remove_dots(out, true);
  return out;
}

// --receipt-header: a header's path as the receipt names it, relative to
// the receipt's directory (STN-228), also when it lies outside it
// (../include/x.hpp): the receipt then checks the header next to it wherever
// the tree is moved or copied, not the one where it was written. Absolute
// only when no relative path leads there (another root). The same for the
// library's source in a contract's `#line` lines.
std::string receiptHeaderName(const std::string& header) {
  llvm::SmallString<256> dirIn(llvm::sys::path::parent_path(receiptOut.getValue()));
  if (dirIn.empty()) dirIn = ".";
  const llvm::SmallString<256> abs = resolvedPath(header), dir = resolvedPath(dirIn);
  if (llvm::sys::path::root_name(abs) != llvm::sys::path::root_name(dir)) return abs.str().str();
  auto a = llvm::sys::path::begin(abs), ae = llvm::sys::path::end(abs);
  auto d = llvm::sys::path::begin(dir), de = llvm::sys::path::end(dir);
  for (; a != ae && d != de && *a == *d; ++a) ++d;
  llvm::SmallString<256> rel;
  for (; d != de; ++d) llvm::sys::path::append(rel, "..");
  for (; a != ae; ++a) llvm::sys::path::append(rel, *a);
  return rel.str().str();
}

// --receipt-out: written after the analysis, as --reasons-out.
int writeReceiptFile(int rc, const pork::ReceiptOut* receipt, llvm::StringRef contractHashes = {},
                     const std::map<std::string, std::string>& definedIn = {}) {
  if (receipt == nullptr || rc == pork::analysisFailed) return rc;
  // SLV-21: a contract the receipt carries under a name a contract file
  // of this run defines would stop every client; stop here instead.
  if (std::string clash = pork::receiptOwnClash(receipt->text, definedIn); !clash.empty()) {
    llvm::errs() << "error: --receipt-out: " << clash << "\n";
    return pork::analysisFailed;
  }
  for (const std::string& name : receipt->leftOut)
    llvm::errs() << "pork: note: '" << name << "' is not defined in --receipt-library=" << receiptLibrary
                 << ": left out of the receipt (STN-228)\n";
  // DIA-8: a client keeps `silver (via R)` only when R's line is in the
  // same receipt (Receipt.cpp); without it the function is Stone there.
  for (const auto& [name, via] : receipt->viaNotExported)
    llvm::errs() << "pork: warning: '" << name << "' is Silver via PORK_EQUIVALENT('" << via
                 << "'), which the receipt does not export: clients read '" << name
                 << "' as Stone; export '" << via << "' or run with --silver-via-equivalent=false (DIA-8)\n";
  std::error_code ec;
  llvm::raw_fd_ostream file(receiptOut, ec);
  if (!ec) {
    // STN-228: the contracts' `#line` paths relative to the receipt, so
    // that the receipt is the same wherever the library is built.
    file << pork::mapLinePaths(receipt->text, "  c ", receiptHeaderName) << contractHashes;
    file.close();
    ec = file.error();
    file.clear_error();  // reported here, not again (fatally) when the stream goes
  }
  if (ec) {
    llvm::errs() << "error: --receipt-out=" << receiptOut << ": " << ec.message() << "\n";
    return pork::analysisFailed;
  }
  return rc;
}

// --verdicts-out: the lines are written during the analysis; whether they
// all reached the file is known only once it is closed. A failure is an
// analysis error (exit 2), as for --reasons-out and --receipt-out.
int writeVerdicts(int rc, std::ofstream& file) {
  if (!file.is_open()) return rc;
  file.close();
  if (file.fail()) {
    llvm::errs() << "error: --verdicts-out=" << verdictsOut << ": cannot write the file\n";
    return pork::analysisFailed;
  }
  return rc;
}

// --reasons-out: the file is written after the analysis; a failure is an
// analysis error (exit 2), as for any other output pork cannot write.
int writeReasons(int rc, const std::string& json) {
  if (reasonsOut.empty()) return rc;
  std::error_code ec;
  llvm::raw_fd_ostream file(reasonsOut, ec);
  if (!ec) {
    file << json;
    file.close();
    ec = file.error();
    file.clear_error();  // reported here, not again (fatally) when the stream goes
  }
  if (ec) {
    llvm::errs() << "error: --reasons-out=" << reasonsOut << ": " << ec.message() << "\n";
    return pork::analysisFailed;
  }
  return rc;
}
llvm::cl::opt<unsigned> rangeBoundNodesOpt(
    "range-bound-nodes",
    llvm::cl::desc("Nodes the STN-191 range check walks per bound before it rejects the range (a test hook)"),
    llvm::cl::init(4096), llvm::cl::Hidden, llvm::cl::cat(category));
llvm::cl::opt<unsigned> rangeBoundPositionsOpt(
    "range-bound-positions",
    llvm::cl::desc("Positions the STN-191 range check keeps per bound before it rejects the range (a test hook)"),
    llvm::cl::init(64), llvm::cl::Hidden, llvm::cl::cat(category));
llvm::cl::opt<bool> flowOracleOpt(
    "flow-oracle",
    llvm::cl::desc("Try to refute --flow with two runs per output part (needs --flow --silver; a test oracle)"),
    llvm::cl::Hidden, llvm::cl::cat(category));
llvm::cl::opt<bool> flowOracleSelfTestOpt(
    "flow-oracle-selftest", llvm::cl::desc("Drop one dependency per output before the oracle (self-test)"),
    llvm::cl::Hidden, llvm::cl::cat(category));
llvm::cl::opt<std::string> keepC(
    "keep-c", llvm::cl::desc("Keep the generated C programs in this directory"),
    llvm::cl::value_desc("dir"), llvm::cl::cat(category));

// Apply defaults after parsing so even options from @files take precedence.
// addOccurrence preserves explicit false and zero through Silver's automatic
// tool selection and budget calculation.
template <typename T>
bool setDefaultOption(llvm::cl::opt<T>& option, const std::optional<T>& value) {
  if (!value || option.getNumOccurrences()) return true;
  return !option.addOccurrence(0, option.ArgStr, std::format("{}", *value));
}

bool applyConfig(pork::AnalysisConfig::Output& output) {
  if (noConfig && configFile.getNumOccurrences()) {
    llvm::errs() << "pork: --config and --no-config cannot be combined\n";
    return false;
  }
  if (noConfig) return true;
  std::optional<std::string> path;
  if (configFile.getNumOccurrences()) path = configFile.getValue();
  auto config = pork::loadConfig(path);
  if (!config) {
    llvm::errs() << "pork: " << config.error() << '\n';
    return false;
  }
  output = config->output;
  if (!silverOpt.getNumOccurrences() && !goldOpt.getNumOccurrences() &&
      !diamondOpt.getNumOccurrences() && !allOpt.getNumOccurrences()) {
    silverOpt = config->level == "silver";
    goldOpt = config->level == "gold";
    allOpt = config->level == "all";
    diamondOpt = config->level == "diamond" || allOpt;
  }
  if (!setDefaultOption(stoneJobs, config->jobs)) return false;
  if (!silverOpt && !goldOpt && !diamondOpt) return true;
  const auto& s = config->silver;
  return setDefaultOption(silverProver, s.prover) && setDefaultOption(silverEffort, s.effort) &&
         setDefaultOption(silverJobs, s.jobs) && setDefaultOption(silverMemory, s.memory) &&
         setDefaultOption(proverTimeout, s.timeout) && setDefaultOption(silverBudget, s.budget) &&
         setDefaultOption(silverHunt, s.hunt) && setDefaultOption(silverEva, s.eva) &&
         setDefaultOption(silverFuzzReach, s.fuzzReach) && setDefaultOption(silverStrict, s.strict) &&
         setDefaultOption(silverCounterexample, s.counterexample);
}

// Stone: en TU per tråd. En TU med std-headers tar några hundra MB, så högst
// en per 2 GB RAM (oomd dödar annars terminalen, se --silver-memory).
unsigned analysisJobs() {
  if (stoneJobs != 0) return stoneJobs;
  unsigned jobs = std::max(1u, std::thread::hardware_concurrency());
  long pages = ::sysconf(_SC_PHYS_PAGES), page = ::sysconf(_SC_PAGE_SIZE);
  if (pages > 0 && page > 0) {
    unsigned long ramMB = static_cast<unsigned long>(pages) / (1024 * 1024 / static_cast<unsigned long>(page));
    jobs = static_cast<unsigned>(std::clamp<unsigned long>(ramMB / 2048, 1, jobs));
  }
  return jobs;
}
}

pork::OracleMode oracleMode() {
  if (!flowOracleOpt) return pork::OracleMode::off;
  return flowOracleSelfTestOpt ? pork::OracleMode::selfTest : pork::OracleMode::on;
}

namespace {
int run(int argc, const char** argv, pork::shield::Run* delivery);
}

namespace {
// Where Pork's own contract files are (std.c, pork_fuzz.h and the others).
// First the directory at the place the build gave it relative to the binary:
// a source tree that has been moved or copied then uses its own files, not
// those of the tree it was configured in. Otherwise the directory the binary
// was built from, for a binary that has been copied out of its build
// directory. Empty when neither holds std.c.
struct ContractsDir {
  std::string beside;  // relative to the binary
  std::string found;   // beside, the built-in directory, or empty
};

ContractsDir findContractsDir(const char* argv0) {
  static int anchor = 0;
  const std::string exe = llvm::sys::fs::getMainExecutable(argv0, &anchor);
  llvm::SmallString<256> beside(llvm::sys::path::parent_path(exe));
  llvm::sys::path::append(beside, PORK_CONTRACTS_REL);
  llvm::sys::path::remove_dots(beside, /*remove_dot_dot=*/true);
  ContractsDir dirs{std::string(beside), {}};
  for (const std::string& dir : {dirs.beside, std::string(PORK_CONTRACTS_DIR)}) {
    if (llvm::sys::fs::exists(dir + "/std.c")) {
      dirs.found = dir;
      break;
    }
  }
  return dirs;
}
}  // namespace

// The report goes to standard output: if it cannot be written (a full disk,
// a closed pipe), also when that shows only at the flush, the analysis is
// not reported, which is an error (exit 2), whatever its verdicts.
int main(int argc, const char** argv) {
  // A closed pipe on standard output is a write error like a full disk:
  // without this, the first write ends pork by SIGPIPE, with no message
  // and no exit status of its own. A handler that does nothing, not
  // SIG_IGN: a caught signal is default again in the provers pork starts,
  // an ignored one would stay ignored there.
  std::signal(SIGPIPE, [](int) {});
  int rc = argc > 1 && std::string_view(argv[1]).starts_with("--shield=")
               ? pork::shield::runShield(argc, argv, run) : run(argc, argv, nullptr);
  std::cout.flush();
  if (!std::cout) {
    llvm::errs() << "pork: error: cannot write the report to standard output\n";
    return pork::analysisFailed;
  }
  return rc;
}

namespace {
std::string programBrand(int argc, const char** argv) {
  // 🐷 i --version och --help: samma villkor som nivåernas emojier (färg på
  // stdout och inte --verdict=word), läst ur argv före parsern, som skriver
  // dem innan de andra flaggorna har värden.
  std::string pig;
  {
    std::string_view mode = "auto", verdict = "both";
    for (int i = 1; i < argc; ++i) {
      std::string_view a(argv[i]);
      if (a == "--") break;
      for (std::string_view prefix : {"--color=", "-color="})
        if (a.starts_with(prefix)) mode = a.substr(prefix.size());
      for (std::string_view prefix : {"--verdict=", "-verdict="})
        if (a.starts_with(prefix)) verdict = a.substr(prefix.size());
    }
    const char* nc = std::getenv("NO_COLOR");
    bool color = mode == "always" || (mode == "auto" && (nc == nullptr || *nc == '\0') && isatty(1) != 0);
    pig = pork::TextReport::mark(color, verdict == "emoji"  ? pork::VerdictStyle::emoji
                                        : verdict == "word" ? pork::VerdictStyle::word
                                                            : pork::VerdictStyle::both);
  }
  return pig.empty() ? "pork" : pig + " pork";
}

std::optional<int> printStandaloneInfo(int argc, const char** argv) {
  // --print-std-trust behöver inga källfiler: före parsern, som kräver dem.
  for (int i = 1; i < argc; ++i)
    if (std::string_view(argv[i]) == "--print-std-trust" || std::string_view(argv[i]) == "-print-std-trust") {
      std::cout << pork::builtinStdTrustText();
      return 0;
    }
  // --explain HLP-n (or --explain=HLP-n) writes a help entry and needs no
  // source files: before the parser, as --print-std-trust.
  for (int i = 1; i < argc; ++i) {
    std::string_view a(argv[i]);
    if (a == "--") break;
    std::optional<std::string_view> id;
    for (std::string_view flag : {"--explain", "-explain"}) {
      if (a == flag) id = i + 1 < argc ? std::string_view(argv[i + 1]) : std::string_view();
      else if (a.starts_with(std::string(flag) + "=")) id = a.substr(flag.size() + 1);
    }
    if (!id) continue;
    if (std::optional<std::string_view> text = pork::helpEntry(*id)) {
      std::cout << *text;
      return 0;
    }
    std::cerr << "pork: --explain: " << (id->empty() ? "expected a help entry" : "no help entry '" + std::string(*id) + "'")
              << "; the entries are:";
    for (const pork::HelpEntry& e : pork::helpEntries()) std::cerr << ' ' << e.id;
    std::cerr << '\n';
    return pork::analysisFailed;
  }
  return std::nullopt;
}

struct RunOptions {
  llvm::cl::opt<std::string> colorOpt{
      "color", llvm::cl::init("auto"), llvm::cl::value_desc("auto|always|never"),
      llvm::cl::desc("Colour the verdict words, with an emoji before the function name, and error:/warning: on "
                     "stderr (auto: only where the stream is a terminal, and not when NO_COLOR is set; always: also "
                     "with NO_COLOR; never)"),
      llvm::cl::cat(category)};
  llvm::cl::opt<std::string> verdictOpt{
      "verdict", llvm::cl::init("both"), llvm::cl::value_desc("both|emoji|word"),
      llvm::cl::desc("With colour on, show the verdict as an emoji before the name and the word (both), only the "
                     "emoji, or only the word; also for error:/warning:. Without colour the line is always the "
                     "plain one"),
      llvm::cl::cat(category)};
  llvm::cl::opt<bool> aiOutput{
      "ai-output", llvm::cl::desc("Show unmet levels and conditional verdicts, fold repeated reasons and count "
                                 "assumptions. Defaults to --progress=no --color=never --hints=yes "
                                 "--silver-findings=first --summary=yes --assumptions=short. Explicit options "
                                 "and TOML settings take precedence"),
      llvm::cl::cat(category)};
  llvm::cl::opt<std::string> summaryOpt{
      "summary", llvm::cl::init("yes"), llvm::cl::value_desc("yes|no|units"),
      llvm::cl::desc("Write a last line on stdout with the number of functions per highest level (yes); the line "
                     "never starts with file:line:column. units: before it, the classes and files whose functions "
                     "all reached Stone, with what they assume"),
      llvm::cl::cat(category)};
  llvm::cl::opt<std::string> progressOpt{
      "progress", llvm::cl::init("auto"), llvm::cl::value_desc("auto|yes|no"),
      llvm::cl::desc("Show how far the run has come on one line of stderr, written over in place and erased "
                     "before the verdicts (auto: when stderr is a terminal with colour allowed). stdout is the "
                     "same either way"),
      llvm::cl::cat(category)};
  llvm::cl::opt<std::string> assumptionsOpt{
      "assumptions", llvm::cl::init("short"), llvm::cl::value_desc("short|full"),
      llvm::cl::desc("How assumptions are written: short (default) groups trusted members by class "
                     "(std::string, std::vector) and leaves out types that only follow another "
                     "(std::allocator); full lists every trusted name as in the trust files"),
      llvm::cl::cat(category)};
  llvm::cl::opt<std::string> hintsOpt{
      "hints", llvm::cl::init("yes"), llvm::cl::value_desc("yes|no"),
      llvm::cl::desc("Write the help entry for a reason last on its line (` [HLP-SPAN-1]`, see "
                     "--explain); no: the lines without it"),
      llvm::cl::cat(category)};
  llvm::cl::opt<std::string> silverFindingsOpt{
      "silver-findings", llvm::cl::init("first"), llvm::cl::value_desc("first|all"),
      llvm::cl::desc("For a function that is not silver: first (default) names the first finding and counts the "
                     "rest (+n more); all also writes every finding on a line of its own under the verdict"),
      llvm::cl::cat(category)};
  llvm::cl::opt<std::string> explainOpt{
      "explain", llvm::cl::value_desc("HLP-n"),
      llvm::cl::desc("Write the help entry HLP-n (what a reason means and what to write instead) and stop; "
                     "needs no source files"),
      llvm::cl::cat(category)};
  std::vector<const char*> args;

  llvm::Expected<clang::tooling::CommonOptionsParser> parse(int argc, const char** argv, const std::string& overview) {
    args.assign(argv, argv + argc);
    {
      bool showWarnings = false;
      for (int i = 1; i < argc; ++i) {
        std::string_view a(argv[i]);
        if (a == "--") break;
        for (std::string_view name : {"--compiler-warnings", "-compiler-warnings"}) {
          if (a == name || a == std::string(name) + "=true" || a == std::string(name) + "=1") showWarnings = true;
          if (a == std::string(name) + "=false" || a == std::string(name) + "=0") showWarnings = false;
        }
      }
      // The compiler's warnings come from the project's flags, often written
      // for another compiler, and are not pork's verdicts: -w unless asked
      // for. pork reads -w as ignoring warnings, so the annotation header's
      // scoped pragmas still apply (Action::BeginInvocation).
      if (!showWarnings) args.insert(args.begin() + 1, "--extra-arg=-w");
      argc = static_cast<int>(args.size());
      argv = args.data();
    }
    return clang::tooling::CommonOptionsParser::create(argc, argv, category, llvm::cl::OneOrMore, overview.c_str());
  }

  bool applyDefaults(const pork::shield::Run* delivery) {
    // Keep the last spelling for diagnostics, including in response files.
    // LLVM's cl::alias forwards only the target name.
    if (allOpt.getPosition() > diamondOpt.getPosition())
      diamondOpt = allOpt.getValue();
    else
      allOpt = false;
    pork::AnalysisConfig::Output output;
    if (!delivery && !applyConfig(output)) return false;
    if (!aiOutput.getNumOccurrences()) aiOutput = output.aiOutput.value_or(false);
    // Only colour and progress differ from the normal defaults. Keep these
    // presentation choices out of the list of explicit prover options.
    if (!colorOpt.getNumOccurrences()) colorOpt = output.color.value_or(aiOutput ? "never" : "auto");
    if (!progressOpt.getNumOccurrences()) progressOpt = output.progress.value_or(aiOutput ? "no" : "auto");
    if (!hintsOpt.getNumOccurrences() && output.hints) hintsOpt = *output.hints;
    if (!summaryOpt.getNumOccurrences() && output.summary) summaryOpt = *output.summary;
    if (!assumptionsOpt.getNumOccurrences() && output.assumptions) assumptionsOpt = *output.assumptions;
    if (!silverFindingsOpt.getNumOccurrences() && output.silverFindings) silverFindingsOpt = *output.silverFindings;
    return true;
  }
};

const char* higherLevelFlag() {
  return allOpt ? "--all" : diamondOpt ? "--diamond" : "--gold";
}

bool validateRunOptions(const RunOptions& options) {
  if (diamondOpt) goldOpt = true;
  if (goldOpt && silverProver != "cbmc") {
    llvm::errs() << "pork: " << higherLevelFlag() << " requires --silver-prover=cbmc\n";
    return false;
  }
  if (goldOpt) silverOpt = true;
  pork::rangeBoundNodes = rangeBoundNodesOpt;
  if (rangeBoundNodesOpt.getNumOccurrences() > 0 && !receiptOut.empty()) {
    llvm::errs() << "pork: --range-bound-nodes cannot be combined with receipt output\n";
    return false;
  }
  pork::rangeBoundPositions = rangeBoundPositionsOpt;
  if (rangeBoundPositionsOpt.getNumOccurrences() > 0 && !receiptOut.empty()) {
    llvm::errs() << "pork: --range-bound-positions cannot be combined with receipt output\n";
    return false;
  }
  if (options.colorOpt != "auto" && options.colorOpt != "always" && options.colorOpt != "never") {
    llvm::errs() << "pork: --color=" << options.colorOpt << ": expected auto, always or never\n";
    return false;
  }
  if (options.verdictOpt != "both" && options.verdictOpt != "emoji" && options.verdictOpt != "word") {
    llvm::errs() << "pork: --verdict=" << options.verdictOpt << ": expected both, emoji or word\n";
    return false;
  }
  if (options.assumptionsOpt != "short" && options.assumptionsOpt != "full") {
    llvm::errs() << "pork: --assumptions=" << options.assumptionsOpt << ": expected short or full\n";
    return false;
  }
  if (options.silverFindingsOpt != "first" && options.silverFindingsOpt != "all") {
    llvm::errs() << "pork: --silver-findings=" << options.silverFindingsOpt << ": expected first or all\n";
    return false;
  }
  if (options.hintsOpt != "yes" && options.hintsOpt != "no") {
    llvm::errs() << "pork: --hints=" << options.hintsOpt << ": expected yes or no\n";
    return false;
  }
  if (options.progressOpt != "auto" && options.progressOpt != "yes" && options.progressOpt != "no") {
    llvm::errs() << "pork: --progress=" << options.progressOpt << ": expected auto, yes or no\n";
    return false;
  }
  if (options.summaryOpt != "yes" && options.summaryOpt != "no" && options.summaryOpt != "units") {
    llvm::errs() << "pork: --summary=" << options.summaryOpt << ": expected yes, no or units\n";
    return false;
  }
  return true;
}

struct ProofOptions {
  bool nativeOnly = false;
  bool nativeProof = false;
  bool standalone = false;
  std::vector<std::string> cbmcRacers;
  bool nativeRace = false;
  bool nativeRacer = false;
  bool cppEnabled = false;
  std::string cppModelPath;
  bool racing = false;
};

std::optional<ProofOptions> validateProofOptions(const RunOptions& options, const std::string& fatal) {
  ProofOptions mode;
  // --silver-effort: bara tidsgränser och bevisarkedja, samma kedja i alla
  // nivåer så att cachen delas (en högre nivå kör bara om timeouts).
  // SLV-89: utan nivå är den quick; en uttrycklig option vinner som förut.
  mode.nativeOnly = silverProver == "esbmc-cpp";
  mode.nativeProof = silverProver == "esbmc-cpp-native";
  mode.standalone = mode.nativeOnly || mode.nativeProof;
  if (mode.standalone) {
    // Check explicit occurrences before Silver effort supplies defaults.
    // Probe-specific flags have their own validation.
    for (const auto& entry : llvm::cl::getRegisteredOptions()) {
      llvm::StringRef name = entry.first;
      if (!entry.second->getNumOccurrences()) continue;
      if (name == "silver-prover" || name == "silver-effort" || name == "silver-timeout" ||
          name == "silver-budget" || name == "silver-memory" || name == "silver-function" ||
          (mode.nativeOnly && name.starts_with("silver-cpp-")) ||
          (mode.nativeProof && name == "silver-jobs" && silverJobs == 1) ||
          (mode.nativeProof && (name == "no-silver-cache" || name == "silver-cache"))) continue;
      if ((mode.nativeProof && (name == "unwind" || name.starts_with("receipt"))) ||
          name.starts_with("silver-") || name == "no-silver-cache" || name == "vector-bound" ||
          name == "vector-growth" || name == "max-array-unwind" || name == "keep-c") {
        llvm::errs() << fatal << "--" << name << " is not used by standalone --silver-prover=" << silverProver << "\n";
        return std::nullopt;
      }
    }
  }
  for (const auto& s : racers) {
    if (s == "esbmc-cpp") mode.nativeRace = true;
    else if (s == "esbmc-cpp-native") mode.nativeRacer = true;
    else mode.cbmcRacers.push_back(s);
  }
  // The standalone participant is an addition to the CBMC solvers. Without
  // the tool the race runs as configured otherwise.
  if (mode.nativeRacer && !mode.cbmcRacers.empty() && !llvm::sys::findProgramByName("esbmc")) {
    llvm::errs() << "pork: silver: esbmc not found, racing without esbmc-cpp-native\n";
    mode.nativeRacer = false;
    racers.erase(std::ranges::find(racers, "esbmc-cpp-native"));
  }
  if (cppObserver && (mode.nativeOnly || !racers.empty() || goldOpt || !keepC.empty())) {
    llvm::errs() << fatal << "--silver-cpp-observer requires standalone CBMC or ESBMC Silver without --keep-c\n";
    return std::nullopt;
  }
  if (cppProve && (silverProver != "cbmc" || cppObserver || !racers.empty() || cppSlice ||
                   cppModel.getNumOccurrences() || goldOpt || !receiptOut.empty() || !keepC.empty() ||
                   oracleMode() != pork::OracleMode::off)) {
    llvm::errs() << fatal << "--silver-cpp-prove requires plain CBMC Silver without observers, custom models or receipts\n";
    return std::nullopt;
  }
  mode.cppEnabled = mode.nativeOnly || mode.nativeRace || cppObserver || cppProve;
  if (cppModel.getNumOccurrences()) {
    llvm::SmallString<256> path;
    if (!mode.cppEnabled || cppModel.empty() || llvm::sys::fs::real_path(cppModel.getValue(), path) ||
        !llvm::sys::fs::is_regular_file(path)) {
      llvm::errs() << fatal << "--silver-cpp-model requires a C++ probe and an existing model file\n";
      return std::nullopt;
    }
    mode.cppModelPath = path.str().str();
  }
  if (cppSlice && (!mode.cppEnabled || silverFunctions.empty())) {
    llvm::errs() << fatal << "--silver-cpp-slice requires a C++ probe and --silver-function\n";
    return std::nullopt;
  }
  if ((mode.cppEnabled || mode.nativeProof) && (!silverOpt || !llvm::sys::findProgramByName("esbmc") ||
      (unwind.getNumOccurrences() && !unwind))) {
    llvm::errs() << fatal << "esbmc-cpp requires --silver, esbmc on PATH and positive unwind\n";
    return std::nullopt;
  }
  if (((mode.nativeRace || mode.nativeRacer) && mode.cbmcRacers.empty()) || (mode.standalone && (goldOpt || silverSolver.getNumOccurrences() ||
      silverConflicts || !keepC.empty() || !receiptOut.empty() || oracleMode() != pork::OracleMode::off))) {
    llvm::errs() << fatal << "esbmc-cpp requires plain --silver-prover=esbmc-cpp or at least one CBMC racer\n";
    return std::nullopt;
  }
  if (silverOpt && silverEffort.empty()) silverEffort = std::string("quick");
  if (!silverEffort.empty()) {
    struct Effort {
      const char* name;
      unsigned prover, eva;
    };
    static constexpr Effort efforts[] = {{"quick", 10, 5}, {"normal", 30, 5}, {"thorough", 120, 5}};
    const Effort* e = nullptr;
    for (const auto& x : efforts)
      if (silverEffort == x.name) e = &x;
    if (!e) {
      llvm::errs() << fatal << "--silver-effort must be quick, normal or thorough\n";
      return std::nullopt;
    }
    if (proverTimeout.getNumOccurrences() == 0) proverTimeout = !racers.empty() && !silverEffort.getNumOccurrences() ? 30 : e->prover;
    if (silverEvaTimeout.getNumOccurrences() == 0) silverEvaTimeout = e->eva;
    if (silverEvaOrder.getNumOccurrences() == 0) silverEvaOrder = std::string("first");
    // Från nivån, inte uttryckligen begärda: saknas verktyget körs Silver
    // utan det (en rad om det), i stället för att hela körningen stoppas.
    if (!mode.standalone && silverEva.getNumOccurrences() == 0) {
      silverEva = static_cast<bool>(llvm::sys::findProgramByName("frama-c"));
      if (!silverEva && silverOpt) llvm::errs() << "pork: silver: frama-c not found, running without Eva\n";
    }
    if (silverCheckC.getNumOccurrences() == 0) silverCheckC = static_cast<bool>(llvm::sys::findProgramByName("cc"));
    if (!mode.standalone && silverFuzzReach.getNumOccurrences() == 0) {
      silverFuzzReach = static_cast<bool>(llvm::sys::findProgramByName("cc"));
      if (!silverFuzzReach && silverOpt) llvm::errs() << "pork: silver: cc not found, running without random reachability runs\n";
    }
    if (!options.aiOutput && silverOpt && !mode.standalone)
      llvm::errs() << "pork: silver: effort " << e->name << " (" << silverProver << " " << proverTimeout << " s"
                   << (silverEva ? ", eva " + std::string(silverEvaOrder) + " " + std::to_string(silverEvaTimeout) + " s"
                                 : std::string())
                   << (silverFuzzReach ? ", random reachability runs" : "") << ")\n";
  }

  if (silverGpu != "off" && (silverGpu != "hunt" || !silverOpt || silverProver != "cbmc")) {
    llvm::errs() << fatal << "--silver-gpu=hunt requires Silver with CBMC (choices: off, hunt)\n";
    return std::nullopt;
  }
  if (silverPrepass != "off" &&
      (!silverOpt || silverProver != "cbmc" ||
       (silverPrepass != "samples" && silverPrepass != "interval" && silverPrepass != "quick"))) {
    llvm::errs() << fatal << "--silver-prepass requires Silver with CBMC and off, samples, interval or quick\n";
    return std::nullopt;
  }
  if (silverBudget && !silverOpt) {
    llvm::errs() << fatal << "--silver-budget requires Silver\n";
    return std::nullopt;
  }
  if (silverViaEquivalentOpt.getNumOccurrences() > 0 && silverViaEquivalentOpt && !silverOpt) {
    llvm::errs() << fatal << "--silver-via-equivalent requires Silver\n";
    return std::nullopt;
  }
  if (silverSmallWitness && (!silverOpt || silverProver != "cbmc")) {
    llvm::errs() << fatal << "--silver-small-witness requires Silver with CBMC\n";
    return std::nullopt;
  }
  mode.racing = !racers.empty();
  if (mode.racing) {
    // Each condition the portfolio needs, named, so that the message says
    // which one the command line breaks.
    std::vector<std::string> broken;
    if (!silverOpt) broken.push_back("it needs --silver");
    if (goldOpt) broken.push_back(std::string("it runs plain Silver, not ") + higherLevelFlag());
    if (silverProver != "cbmc") broken.push_back("it needs --silver-prover=cbmc");
    if (silverSolver.getNumOccurrences()) broken.push_back("it chooses the solvers itself: leave out --silver-solver");
    if (silverConflicts) broken.push_back("it cannot run with --silver-conflicts");
    if (!keepC.empty()) broken.push_back("it cannot run with --keep-c");
    if (silverEvaOrder != "first") broken.push_back("it needs --silver-eva-order=first");
    if (oracleMode() != pork::OracleMode::off) broken.push_back("it cannot run with --flow-oracle");
    if (!receiptOut.empty()) broken.push_back("it cannot write a receipt (--receipt-out)");
    if (!firstSeconds || !retrySeconds || (proverTimeout.getNumOccurrences() && !proverTimeout))
      broken.push_back("--silver-first-timeout, --silver-retry-timeout and --silver-timeout shall be above 0");
    if (retryGrowth < vectorGrowth || retryGrowth >= std::numeric_limits<unsigned>::max() - vectorBound)
      broken.push_back("--silver-retry-growth shall be at least --vector-growth");
    if (silverJobs && silverJobs < racers.size())
      broken.push_back("--silver-jobs shall be at least the number of solvers (" + std::to_string(racers.size()) + ")");
    if (!broken.empty()) {
      llvm::errs() << fatal << "--silver-racers: ";
      for (std::size_t i = 0; i < broken.size(); ++i) llvm::errs() << (i ? "; " : "") << broken[i];
      llvm::errs() << "\n";
      return std::nullopt;
    }
    std::set<std::string> seen;
    for (const auto& s : racers) {
      if (!seen.insert(s).second || (s != "esbmc-cpp" && s != "esbmc-cpp-native" && s != "minisat" && s != "minisat-raw" &&
          ((s != "cadical" && s != "z3" && s != "bitwuzla" && s != "cvc5") || !llvm::sys::findProgramByName(s)))) {
        llvm::errs() << fatal << "--silver-racers: duplicate, unsupported or unavailable solver '" << s << "'\n";
        return std::nullopt;
      }
    }
  } else if (firstSeconds.getNumOccurrences() || retrySeconds.getNumOccurrences() || retryGrowth.getNumOccurrences()) {
    llvm::errs() << fatal << "--silver-first-timeout, --silver-retry-timeout and --silver-retry-growth need --silver-racers\n";
    return std::nullopt;
  }
  const bool useAuto = silverAuto.getNumOccurrences() ? silverAuto.getValue()
                                                     : silverOpt && silverProver == "cbmc";
  if (useAuto) {
    if (!silverOpt || silverProver != "cbmc") {
      llvm::errs() << fatal << "--silver-auto requires Silver with CBMC\n";
      return std::nullopt;
    }
    if (!mode.racing && !silverSolver.getNumOccurrences() && !silverConflicts) silverSolver = std::string("auto");
    if (!silverLoopGenerator.getNumOccurrences()) silverLoopGenerator = std::string("builtin");
    if (!silverSliceInduction.getNumOccurrences()) silverSliceInduction = true;
    if (!silverAccumulatorInduction.getNumOccurrences()) silverAccumulatorInduction = true;
    if (!silverFindBound.getNumOccurrences()) silverFindBound = true;
    if (!silverBudget.getNumOccurrences() && proverTimeout) {
      // Preserve an explicitly unlimited timeout. Saturate very large limits.
      const unsigned timeout = proverTimeout;
      silverBudget = timeout > std::numeric_limits<unsigned>::max() / 3
                       ? std::numeric_limits<unsigned>::max() : std::max(30u, 3 * timeout);
    }
  }
  if (!options.aiOutput && silverBudget) llvm::errs() << "pork: silver: function budget " << silverBudget << " s\n";
  if (silverSolver == "auto" && (!silverOpt || silverProver != "cbmc" || silverConflicts != 0)) {
    llvm::errs() << fatal << "--silver-solver=auto requires Silver with CBMC and no conflict limit\n";
    return std::nullopt;
  }
  if (silverLoopGenerator != "off" &&
      (!silverOpt || silverProver != "cbmc" || (silverLoopGenerator != "builtin" &&
       silverLoopGenerator != "eldarica" && silverLoopGenerator != "golem" && silverLoopGenerator != "spacer"))) {
    llvm::errs() << fatal << "--silver-loop-generator requires --silver, CBMC and builtin, eldarica, golem or spacer\n";
    return std::nullopt;
  }
  if (silverSliceInduction && (!silverOpt || silverProver != "cbmc")) {
    llvm::errs() << fatal << "--silver-slice-induction requires --silver and CBMC\n";
    return std::nullopt;
  }
  if (silverAccumulatorInduction && (!silverOpt || silverProver != "cbmc")) {
    llvm::errs() << fatal << "--silver-accumulator-induction requires --silver and CBMC\n";
    return std::nullopt;
  }
  if (silverInductionStats && !silverOpt) {
    llvm::errs() << fatal << "--silver-induction-stats needs --silver\n";
    return std::nullopt;
  }
  if (silverFindBound && !silverOpt) {
    llvm::errs() << fatal << "--silver-find-bound needs --silver\n";
    return std::nullopt;
  }
  if (!silverFunctions.empty() && !silverOpt) {
    llvm::errs() << fatal << "--silver-function needs --silver\n";
    return std::nullopt;
  }
  if (silverCounterexample && (!silverOpt || silverProver != "cbmc")) {
    llvm::errs() << fatal << "--silver-counterexample requires --silver and CBMC\n";
    return std::nullopt;
  }

  return mode;
}

struct RunInputs {
  pork::LoanOptions loans;
  pork::TrustList trust;
  pork::Receipts receipts;
  std::map<std::string, std::string> receiptLoans;
  // SLV-249: the receipts' functions with a proved declared exit (USR -> type).
  std::map<std::string, std::string> receiptExits;
  std::optional<pork::ReceiptOut> receiptOutData;
  pork::StackOptions stack;
};

// SLV-250, SLV-251: the frames under --stack-usage and the stack summary
// data. An error is a message that stops the analysis.
// SLV-256: N, NK or NM bytes, more than 0 and within 64 bits.
std::optional<std::uint64_t> stackBytes(std::string_view text) {
  std::uint64_t scale = 1;
  if (text.ends_with('K')) scale = 1024;
  else if (text.ends_with('M')) scale = 1024 * 1024;
  if (scale != 1) text.remove_suffix(1);
  if (text.empty() || !std::ranges::all_of(text, [](char c) { return c >= '0' && c <= '9'; })) return std::nullopt;
  std::uint64_t n = 0;
  auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), n);
  if (ec != std::errc{} || end != text.data() + text.size() || n == 0) return std::nullopt;
  std::uint64_t bytes = 0;
  if (__builtin_mul_overflow(n, scale, &bytes)) return std::nullopt;
  return bytes;
}

std::optional<std::string> loadStackInputs(pork::StackOptions& stack) {
  if (!threadStackOpt.empty() && stackLimitOpt.empty()) return "--thread-stack needs --stack-limit";
  if (stackUsageDir.empty()) {
    if (!stackSummaryFile.empty()) return "--stack-summary needs --stack-usage";
    if (!stackLimitOpt.empty()) return "--stack-limit needs --stack-usage";
    return std::nullopt;
  }
  if (!stackLimitOpt.empty()) {
    stack.limit = stackBytes(stackLimitOpt);
    if (!stack.limit) return "--stack-limit " + stackLimitOpt + ": not a number of bytes (N, NK or NM, more than 0)";
  }
  if (!threadStackOpt.empty()) {
    auto bytes = stackBytes(threadStackOpt);
    if (!bytes) return "--thread-stack " + threadStackOpt + ": not a number of bytes (N, NK or NM, more than 0)";
    stack.threadStack = *bytes;
  }
  const std::string& dir = stackUsageDir;
  if (!llvm::sys::fs::is_directory(dir)) return "--stack-usage " + dir + ": not a directory";
  std::vector<std::string> files;
  std::error_code ec;
  for (llvm::sys::fs::recursive_directory_iterator it(dir, ec), end; it != end && !ec; it.increment(ec))
    if (llvm::StringRef(it->path()).ends_with(".su") && it->type() != llvm::sys::fs::file_type::directory_file)
      files.push_back(it->path());
  if (ec) return "--stack-usage " + dir + ": " + ec.message();
  if (files.empty()) return "--stack-usage " + dir + ": no .su file";
  std::ranges::sort(files);
  auto read = [](const std::string& file) -> std::optional<std::string> {
    std::ifstream in(file, std::ios::binary);
    if (!in) return std::nullopt;
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
  };
  for (const std::string& file : files) {
    auto text = read(file);
    if (!text) return "--stack-usage " + dir + ": cannot read " + file;
    if (auto e = pork::addStackUsage(stack.frames, *text, file))
      return e->file + ":" + std::to_string(e->line) + ": " + e->message;
  }
  if (auto e = pork::addStackSummary(stack.summary, pork::builtinStackSummaryText(), "summaries/stack.txt"))
    return e->file + ":" + std::to_string(e->line) + ": " + e->message;
  if (!stackSummaryFile.empty()) {
    auto text = read(stackSummaryFile);
    if (!text) return "--stack-summary " + stackSummaryFile + ": cannot read the file";
    if (auto e = pork::addStackSummary(stack.summary, *text, stackSummaryFile))
      return e->file + ":" + std::to_string(e->line) + ": " + e->message;
    stack.summaryFile = stackSummaryFile;
  }
  stack.dir = dir;
  return std::nullopt;
}

bool prepareRunInputs(RunInputs& inputs, const std::string& fatal) {
  inputs.loans.allReasons = !reasonsOut.empty();
  inputs.loans.dumpSummaries = dumpLoanSummary;
  if (loansOpt == "report") inputs.loans.mode = pork::LoanMode::report;
  else if (loansOpt == "enforce") inputs.loans.mode = pork::LoanMode::enforce;
  else {
    llvm::errs() << fatal << "--loans must be enforce or report (the model is always on)\n";
    return false;
  }

  if (auto lib = pork::loadLoanSummaries(summariesFile); lib) {
    inputs.loans.summaries = std::move(*lib);
  } else {
    llvm::errs() << fatal << lib.error() << '\n';
    return false;
  }

  if (auto e = loadStackInputs(inputs.stack)) {
    llvm::errs() << fatal << *e << '\n';
    return false;
  }
  if (heapOpt) {  // SLV-260: the bound is looked for only after a Silver proof
    if (!silverOpt && !goldOpt && !diamondOpt) {
      llvm::errs() << fatal << "--heap needs --silver\n";
      return false;
    }
    inputs.stack.heap = true;
    // SLV-259: a line of another form in the data stops the analysis.
    auto summary = pork::parseHeapSummary(pork::builtinHeapSummaryText());
    if (!summary) {
      llvm::errs() << fatal << "summaries/heap.txt: " << summary.error() << '\n';
      return false;
    }
    inputs.stack.heapSummary = std::move(*summary);
  }

  if (!noStdTrust) inputs.trust = pork::builtinStdTrust();
  for (const std::string& file : trustFiles) {
    auto loaded = pork::loadTrustList(file);
    if (!loaded) {
      llvm::errs() << fatal << loaded.error() << '\n';
      return false;
    }
    pork::mergeTrustList(inputs.trust, *loaded);
  }
  if (!receiptFiles.empty()) {
    auto loaded = loadReceipts();
    if (!loaded) {
      llvm::errs() << fatal << loaded.error() << '\n';
      return false;
    }
    inputs.receipts = std::move(*loaded);
    inputs.trust.receipts = &inputs.receipts;
  }
  // STN-228, STN-62: the receipts' loan summaries, for calls of their functions.
  inputs.receiptLoans = inputs.receipts.loanSummaries();
  inputs.receiptExits = inputs.receipts.exits();
  if (!inputs.receiptLoans.empty()) inputs.loans.imports = &inputs.receiptLoans;
  if (!receiptOut.empty()) {
    inputs.trust.writingReceipt = true;
    if (receiptLibrary.empty()) {
      llvm::errs() << fatal << "--receipt-out needs --receipt-library: the library file the receipt is for\n";
      return false;
    }
    std::optional<std::string> sha = sha256Of(receiptLibrary);
    if (!sha) {
      llvm::errs() << fatal << "--receipt-library=" << receiptLibrary << ": cannot read the file\n";
      return false;
    }
    inputs.receiptOutData = pork::ReceiptOut{PORK_VERSION, std::string(llvm::sys::path::filename(receiptLibrary)), *sha, {}, ""};
    inputs.receiptOutData->top = diamondOpt ? pork::LevelName::diamond
                          : goldOpt  ? pork::LevelName::gold
                                     : pork::LevelName::silver;
    std::expected<std::set<std::string>, std::string> symbols = definedSymbols(receiptLibrary);
    if (!symbols) {
      llvm::errs() << fatal << "--receipt-library=" << receiptLibrary << ": " << symbols.error() << "\n";
      return false;
    }
    inputs.receiptOutData->symbols = std::move(*symbols);
    for (const std::string& header : receiptHeaders) {
      std::optional<std::string> h = sha256Of(header);
      if (!h) {
        llvm::errs() << fatal << "--receipt-header=" << header << ": cannot read the file\n";
        return false;
      }
      llvm::SmallString<256> real;
      if (llvm::sys::fs::real_path(header, real)) {
        llvm::errs() << fatal << "cannot resolve receipt header " << header << "\n";
        return false;
      }
      inputs.receiptOutData->inputHeaders.emplace(real.str());
      inputs.receiptOutData->headers.emplace_back(receiptHeaderName(header), *h);
    }
  }
  if (!assumeFields.empty()) {
    if (assumeFields != "all") {
      llvm::errs() << fatal << "--assume-fields: expected 'all'\n";
      return false;
    }
    inputs.trust.allFields = true;
  }

  return true;
}

std::string observeCpp(const pork::ClangFactsSource& source, const std::string& cppModelPath,
                     const pork::FunctionFacts& f, unsigned stage, unsigned seconds) {
  const unsigned depth = unwind.getNumOccurrences() ? unwind.getValue() : (stage == 1 ? 20 : 80);
  std::string prefix = "pork: esbmc-cpp (experimental): " + f.file + ":" + std::to_string(f.line) + " " + f.name + " stage=" + std::to_string(stage) +
                       " unwind=" + std::to_string(depth) + " ";
  const auto& probes = source.cppProbes;
  auto it = probes.find(f.usr);
  if (it == probes.end()) return prefix + "skipped (unsupported C++ signature, object or source location)";
  auto flags = it->second.flags;
  if (!cppModelPath.empty()) {
    flags.insert(flags.end(), {"--include-file", cppModelPath});
    prefix += "[experimental model=" + cppModelPath + "] ";
  }
  return prefix + pork::runCppProbe(it->second.program, flags, depth, seconds, silverMemory) + it->second.domain;
  }

// Saved answers, for every kind of proof (default ~/.cache/pork/silver).
std::string cacheDirectory() {
  std::string dir = silverCache;
  if (dir.empty()) {
    llvm::SmallString<128> home;
    if (const char* xdg = std::getenv("XDG_CACHE_HOME"); xdg != nullptr && *xdg != '\0')
      home = xdg;
    else if (llvm::sys::path::home_directory(home))
      llvm::sys::path::append(home, ".cache");
    llvm::sys::path::append(home, "pork", "silver");
    dir = std::string(home);
  }
  return dir;
}

void printStandaloneSummary(const pork::esbmc_cpp::ProofCache& standaloneProofs, const RunOptions& options) {
  if (options.aiOutput) return;
  if (noSilverCache) {
    if (standaloneProofs.stored() > 0)
      llvm::errs() << "pork: silver: saved " << standaloneProofs.stored() << " of " << standaloneProofs.misses()
                   << " standalone proofs (" << standaloneProofs.dir() << ")\n";
  } else if (standaloneProofs.hits() + standaloneProofs.misses() > 0)
    llvm::errs() << "pork: silver: " << standaloneProofs.hits() << " of "
                 << standaloneProofs.hits() + standaloneProofs.misses() << " standalone proofs from cache ("
                 << standaloneProofs.dir() << ")\n";
  }

struct AnalysisRun {
  pork::ClangFactsSource& source;
  pork::TrustList& trust;
  pork::shield::Report& report;
  const std::vector<std::string>& only;
  const pork::Receipts& receipts;
  pork::ReceiptOut* receiptPtr;
  std::ofstream& verdictsFile;
  const RunOptions& options;
  const ProofOptions& mode;
  const ContractsDir& contractsDirs;
  const std::string& fatal;
  const char* executable;
  pork::shield::Run* delivery;
  const pork::esbmc_cpp::ProofCache& standaloneProofs;
  const std::function<void(const pork::FunctionFacts&)>& observer;
  const pork::StackOptions& stack;

  int runStoneOrNative(const pork::StandaloneProof& independent);
  int runSilver(const pork::AdditionalProof& additional, const std::optional<pork::StandaloneRacer>& nativeParticipant);
};

int AnalysisRun::runStoneOrNative(const pork::StandaloneProof& independent) {
  std::string json;
  int rc = pork::analyse(source, trust, report, nullptr, 1, only, pork::OracleMode::off, flowOpt, !noWarnings, silverFunctions,
                         reasonsOut.empty() ? nullptr : &json, receiptPtr, 0, {}, observer, {}, independent, false,
                         stack);
  printStandaloneSummary(standaloneProofs, options);
  report.finish();
  return writeReceiptFile(writeVerdicts(writeReasons(rc, json), verdictsFile), receiptPtr);
}

int AnalysisRun::runSilver(const pork::AdditionalProof& additional,
                           const std::optional<pork::StandaloneRacer>& nativeParticipant) {
  const std::string& contractsDir = contractsDirs.found;
  // Without its contract files no proof program can be built: say so once,
  // not as a failed proof of every function.
  if (contractsDir.empty()) {
    llvm::errs() << fatal << "--silver: the contract files (std.c) are not in " << contractsDirs.beside << " or "
                 << PORK_CONTRACTS_DIR << ": build pork again if its source tree was moved\n";
    return pork::analysisFailed;
  }
  std::vector<std::string> contracts{contractsDir + "/std.c"};
  contracts.insert(contracts.end(), contractFiles.begin(), contractFiles.end());
  const std::size_t ownContracts = contracts.size();
  // Record the inputs before adding temporary files from imported receipts.
  // Comments keep the hashes informational even for older readers.
  std::string contractHashes;
  if (receiptPtr) {
    llvm::raw_string_ostream out(contractHashes);
    for (const auto& path : contracts) {
      auto hash = sha256Of(path);
      if (!hash) {
        llvm::errs() << fatal << "--receipt-out: cannot read contract file " << path << "\n";
        return pork::analysisFailed;
      }
      out << "# contract ";
      out.write_escaped(llvm::sys::path::filename(path)) << " sha256 " << *hash << "\n";
    }
  }
  // SLV-21: one contract per function over the receipts too.
  if (std::string clash = receipts.contractClash(); !clash.empty()) {
    llvm::errs() << fatal << "--receipt: " << clash << "\n";
    return pork::analysisFailed;
  }
  // STN-228: the receipts' contracts, a C file each, for the calls of their
  // silver functions; removed when pork ends.
  std::vector<std::unique_ptr<llvm::FileRemover>> receiptContracts;
  for (const std::string& text : receipts.contracts()) {
    llvm::SmallString<128> path;
    int fd = -1;
    if (llvm::sys::fs::createTemporaryFile("pork-receipt", "c", fd, path)) {
      llvm::errs() << fatal << "--receipt: cannot write a contract file\n";
      return pork::analysisFailed;
    }
    {
      llvm::raw_fd_ostream out(fd, /*shouldClose=*/true);
      out << text;
    }
    receiptContracts.push_back(std::make_unique<llvm::FileRemover>(path));
    contracts.push_back(std::string(path));
  }
  // SLV-21: a function has one contract. A prover that is given two
  // definitions uses one of them and does not say which. A definition
  // counts when clang sees it, in either reading of the file, or CBMC
  // does: the proof reads the files with a preprocessor and name rules of
  // its own. Two receipts are compared above (contractClash). Also
  // with receipts alone: a receipt's contract may define a name std.c
  // defines (a function `std__abs(int)` of the library is std__abs__int).
  // The names each file defines, in every reading a prover uses; also for
  // --receipt-out alone, which checks the receipt it writes against them.
  std::vector<std::set<std::string>> definitions;
  if (contracts.size() > 1 || receiptPtr != nullptr) {
    // With Eva, the file as Frama-C reads it too (__FRAMAC__, its own
    // preprocessor): it takes the first of two definitions with a warning.
    // What it adds to every file (the header's declarations) is not the file's.
    const std::string evaHeader = contractsDir + "/pork_eva.h";
    // CBMC's readings are saved (ContractReadings), by cbmc, pork and the
    // text cbmc's own preprocessor makes of the file (cbmc --preprocess,
    // about a sixth of a reading). Frama-C's are made every run: its
    // preprocessing is not one to repeat outside it.
    pork::ContractReadings saved(cacheDirectory(), noSilverCache);
    static int self = 0;
    const std::string porkBinary = llvm::sys::fs::getMainExecutable(executable, &self);
    using Names = std::expected<std::set<std::string>, std::string>;
    auto cbmcReading = [&](const std::string& file, bool unsignedChar) -> Names {
      auto read = [&] { return pork::cbmcContractDefinitions("cbmc", file, {contractsDir}, unsignedChar); };
      if (!llvm::sys::findProgramByName("cbmc")) return read();  // no reading, nothing to save
      auto text = pork::cbmcPreprocessed("cbmc", file, {contractsDir}, unsignedChar);
      if (!text) return read();  // the reading says why
      auto key = pork::ContractReadings::key(unsignedChar ? "cbmc --unsigned-char" : "cbmc", {"cbmc", porkBinary},
                                             *text);
      if (key)
        if (auto names = saved.saved(*key)) return *names;
      Names names = read();
      if (names && key) saved.save(*key, *names);
      return names;
    };
    auto evaDefinitions = [&](const std::string& file) {
      std::set<std::string> names;
      llvm::SmallString<128> printed;
      if (!silverEva || llvm::sys::fs::createTemporaryFile("pork-eva-contract", "c", printed)) return names;
      llvm::FileRemover remove(printed);
      if (pork::framacPrintedContract("frama-c", file, evaHeader, {contractsDir}, std::string(printed)))
        names = pork::contractDefinitions(std::string(printed), {contractsDir});
      return names;
    };
    std::set<std::string> evaAdds;
    if (silverEva) {
      llvm::SmallString<128> empty;
      if (!llvm::sys::fs::createTemporaryFile("pork-empty", "c", empty)) {
        llvm::FileRemover remove(empty);
        evaAdds = evaDefinitions(std::string(empty));
      }
    }
    for (std::size_t k = 0; k < contracts.size(); ++k) {
      std::set<std::string> names = pork::contractDefinitions(contracts[k], {contractsDir});
      // A file CBMC does not read is no file it proves with: stop when it
      // proves, say so otherwise (the check then has clang's reading).
      // Read with plain char both ways (SLV-2): a unit's proof takes it as
      // the unit does, and the units are not known here yet.
      std::expected<std::set<std::string>, std::string> cbmcNames;
      for (const bool unsignedChar : {false, true}) {
        cbmcNames = cbmcReading(contracts[k], unsignedChar);
        if (!cbmcNames) break;
        names.merge(*cbmcNames);
      }
      if (!cbmcNames && silverProver == "cbmc") {
        llvm::errs() << fatal << "--contracts: cbmc cannot read "
                     << (k < ownContracts ? contracts[k] : std::string("the contracts of a receipt")) << ": "
                     << cbmcNames.error() << "\n";
        return pork::analysisFailed;
      } else if (!cbmcNames) {
        llvm::errs() << "pork: silver: cbmc cannot read "
                     << (k < ownContracts ? contracts[k] : std::string("the contracts of a receipt")) << " ("
                     << cbmcNames.error() << "); the check of one contract per function reads it with clang only\n";
      }
      for (const std::string& name : evaDefinitions(contracts[k]))
        if (!evaAdds.contains(name)) names.insert(name);
      definitions.push_back(std::move(names));
    }
  }
  std::map<std::string, std::string> ownDefinedIn;  // for --receipt-out
  for (std::size_t k = 0; k < definitions.size() && k < ownContracts; ++k)
    for (const std::string& name : definitions[k]) ownDefinedIn.try_emplace(name, contracts[k]);
  // SLV-21: the contracts of the --contracts files (k 0 is contracts/std.c;
  // a receipt's contracts come after ownContracts) are trusted contracts.
  for (std::size_t k = 1; k < definitions.size() && k < ownContracts; ++k)
    for (const std::string& name : definitions[k]) trust.contractFiles.try_emplace(name, contracts[k]);
  if (delivery != nullptr) {  // SHD-13: the Shield report names each file by its hash
    std::map<std::string, std::string> hashes;
    for (std::size_t k = 1; k < ownContracts; ++k) hashes[contracts[k]] = sha256Of(contracts[k]).value_or("unreadable");
    for (const auto& [name, file] : trust.contractFiles)
      delivery->contractFiles.emplace(name, pork::shield::Run::ContractFile{file, hashes.at(file)});
  }
  if (contracts.size() > 1) {
    std::map<std::string, std::size_t> definedIn;
    for (std::size_t k = 0; k < contracts.size(); ++k) {
      for (const std::string& name : definitions[k]) {
        auto [known, fresh] = definedIn.try_emplace(name, k);
        if (fresh || (known->second >= ownContracts && k >= ownContracts)) continue;
        auto shown = [&](std::size_t i) {
          return i < ownContracts ? contracts[i] : std::string("the contracts of a receipt");
        };
        llvm::errs() << fatal << (contractFiles.empty() ? "--receipt" : "--contracts") << ": '" << name
                     << "' has a contract in both " << shown(known->second)
                     << " and " << shown(k) << ": a function has one contract, remove one of them\n";
        return pork::analysisFailed;
      }
    }
  }
  std::unique_ptr<pork::IProver> proverPtr;
  pork::CbmcProver* portfolio = nullptr;
  pork::CbmcProver* diamondSmt = nullptr;  // DIA-4: Bitwuzla first for equality queries
  pork::CbmcProver::Options raceOptions;
  std::unique_ptr<pork::CbmcProver> samplePtr;
  std::unique_ptr<pork::CbmcProver> huntPtr;  // sökpasset, bara med cbmc
  if (silverProver == "cbmc") {
    pork::CbmcProver::Options options;
    options.contracts = contracts;
    options.includeDirs = {contractsDir};
    options.unwind = unwind;
    options.rounds = std::max<unsigned>(unwind, vectorBound + vectorGrowth) + 1;  // SLV-86
    options.timeoutSeconds = proverTimeout;
    options.keepDir = keepC;
    options.memoryLimitMB = silverMemory;
    // cadical when installed: on programs heavy in floating point, minisat's
    // time varies widely with the form of the formula.
    std::string solver = mode.racing ? mode.cbmcRacers.front() : silverSolver.getValue();
    if (solver.empty() || solver == "auto") {
      solver = llvm::sys::findProgramByName("cadical") ? "cadical" : "minisat";
      if (solver == "minisat") llvm::errs() << "pork: silver: cadical not found, using minisat\n";
    }
    options.solver = solver;
    options.strict = silverStrict;
    options.counterexample = silverCounterexample;
    if (solver != "minisat" && solver != "minisat-raw" && !llvm::sys::findProgramByName(solver)) {
      llvm::errs() << fatal << "solver '" << solver << "' not found\n";
      return pork::analysisFailed;
    }
    // SLV-90: konfliktgränsen bara med cadical (-c N).
    if (silverConflicts != 0) {
      if (llvm::sys::path::stem(solver) != "cadical") {
        llvm::errs() << fatal << "--silver-conflicts needs --silver-solver=cadical (solver is '" << solver << "')\n";
        return pork::analysisFailed;
      }
      options.conflicts = silverConflicts;
    }
    if (silverPrepass == "samples" || silverPrepass == "quick") {
      auto probe = options;
      probe.timeoutSeconds = proverTimeout ? std::min<unsigned>(proverTimeout, 1) : 1;
      probe.keepDir.clear();
      samplePtr = std::make_unique<pork::CbmcProver>(std::move(probe));
    }
    if (silverHunt != 0) {
      // Sökpasset: samma kontroller, högst --unwind varv (så att porks
      // varvräknare aldrig når sin gräns i passet), egen tidsgräns.
      pork::CbmcProver::Options hunt = options;
      hunt.hunt = std::min<unsigned>(silverHunt, unwind);
      hunt.timeoutSeconds = silverHuntTimeout;
      hunt.keepDir.clear();
      hunt.conflicts = 0;
      if (hunt.hunt != 0) huntPtr = std::make_unique<pork::CbmcProver>(std::move(hunt));
    }
    options.portfolio = silverSolver == "auto";
    options.diamondBitwuzla = ((diamondOpt && silverSolver.empty()) || options.portfolio) && !options.conflicts &&
                               llvm::sys::findProgramByName("bitwuzla");
    options.vectorBZ3 = options.portfolio && !options.conflicts && llvm::sys::findProgramByName("z3");
    if (mode.racing) raceOptions = options;
    options.diamondEquality = diamondBitwuzlaOpt && options.diamondBitwuzla;
    const bool smtFirst = options.diamondEquality;
    auto cbmc = std::make_unique<pork::CbmcProver>(std::move(options));
    if (silverSolver == "auto") portfolio = cbmc.get();
    if (smtFirst) diamondSmt = cbmc.get();
    proverPtr = std::move(cbmc);
  } else if (silverProver == "esbmc") {
    if (silverConflicts != 0) {
      llvm::errs() << fatal << "--silver-conflicts needs --silver-prover=cbmc with cadical\n";
      return pork::analysisFailed;
    }
    pork::EsbmcProver::Options options;
    options.contracts = contracts;
    options.includeDirs = {contractsDir};
    options.unwind = unwind;
    options.rounds = std::max<unsigned>(unwind, vectorBound + vectorGrowth) + 1;  // SLV-86
    options.timeoutSeconds = proverTimeout;
    options.keepDir = keepC;
    options.memoryLimitMB = silverMemory;
    options.strict = silverStrict;
    if (silverSolver.getNumOccurrences() > 0) options.solver = silverSolver;  // annars bitwuzla
    if (!pork::EsbmcProver::knownSolver(options.solver)) {
      llvm::errs() << fatal << "esbmc has no solver '" << options.solver << "'\n";
      return pork::analysisFailed;
    }
    proverPtr = std::make_unique<pork::EsbmcProver>(std::move(options));
  } else {
    llvm::errs() << fatal << "unknown prover '" << silverProver << "' (cbmc or esbmc)\n";
    return pork::analysisFailed;
  }
  pork::PendingProof* gate = nullptr;
  if (mode.racing) {
    auto pending = std::make_unique<pork::PendingProof>(std::move(proverPtr));
    gate = pending.get();
    proverPtr = std::move(pending);
  }
  std::unique_ptr<pork::EvaProver> evaPtr;
  std::unique_ptr<pork::WithEvaProver> evaFirstPtr;
  if (silverEva) {
    pork::EvaProver::Options options;
    options.contracts = contracts;
    options.includeDirs = {contractsDir};
    options.header = contractsDir + "/pork_eva.h";
    options.precision = silverEvaPrecision;
    options.strict = silverStrict;
    options.timeoutSeconds = silverEvaTimeout;
    options.memoryLimitMB = silverMemory;
    if (!keepC.empty()) options.keepDir = keepC + "/eva";
    if (!llvm::sys::findProgramByName(options.framac)) {
      llvm::errs() << fatal << "--silver-eva: frama-c not found\n";
      return pork::analysisFailed;
    }
    evaPtr = std::make_unique<pork::EvaProver>(std::move(options));
    pork::EvaOrder order;
    if (silverEvaOrder == "first")
      order = pork::EvaOrder::First;
    else if (silverEvaOrder == "after")
      order = pork::EvaOrder::After;
    else if (silverEvaOrder == "race")
      order = pork::EvaOrder::Race;
    else {
      llvm::errs() << fatal << "--silver-eva-order must be first, after or race\n";
      return pork::analysisFailed;
    }
    evaFirstPtr = std::make_unique<pork::WithEvaProver>(*evaPtr, *proverPtr, order);
  }
  pork::IProver* inner = evaFirstPtr ? static_cast<pork::IProver*>(evaFirstPtr.get()) : proverPtr.get();
  std::unique_ptr<pork::HuntFirstProver> huntFirstPtr;
  if (huntPtr) {
    huntFirstPtr = std::make_unique<pork::HuntFirstProver>(*huntPtr, *inner);
    inner = huntFirstPtr.get();
  }
  std::unique_ptr<pork::CbmcProver> gpuReplay;
  std::unique_ptr<pork::GpuHuntProver> gpu;
  std::unique_ptr<pork::HuntFirstProver> gpuFirst;
  if (silverGpu == "hunt") {
    std::string helper;
#ifdef PORK_OPENCL
    static int anchor;
    auto exe = llvm::sys::fs::getMainExecutable(executable, &anchor);
    llvm::SmallString<256> path(llvm::sys::path::parent_path(exe));
    llvm::sys::path::append(path, "pork-gpu-hunt");
    if (llvm::sys::fs::can_execute(path)) helper = path.str().str();
#endif
    if (helper.empty()) llvm::errs() << "pork: silver: OpenCL helper unavailable, using normal search\n";
    // In a race the proof slot only says that a solver must run. A sampled
    // input is then replayed by the first participant's solver, within the
    // first round's deadline, before any participant starts.
    if (mode.racing) {
      auto replay = raceOptions;
      replay.timeoutSeconds = firstSeconds;
      replay.keepDir.clear();
      gpuReplay = std::make_unique<pork::CbmcProver>(std::move(replay));
    }
    gpu = std::make_unique<pork::GpuHuntProver>(helper, gpuReplay ? *gpuReplay : *proverPtr);
    auto library = pork::GpuHuntProver::library(contracts, {contractsDir});
    if (library.empty())
      llvm::errs() << "pork: silver: OpenCL search runs without the contract functions: their text is over 100000 bytes\n";
    gpu->setLibrary(std::move(library));
    gpuFirst = std::make_unique<pork::HuntFirstProver>(*gpu, *inner);
    inner = gpuFirst.get();
  }
  std::unique_ptr<pork::Prepass> prepass;
  if (silverPrepass != "off") {
    prepass = std::make_unique<pork::Prepass>(silverPrepass, samplePtr.get(), *inner);
    inner = prepass.get();
  }
  std::unique_ptr<pork::FuzzReachProver> fuzzPtr;
  if (silverFuzzReach) {
    pork::FuzzReachProver::Options options;
    options.runtimeDir = contractsDir;
    options.contracts = contracts;
    options.includeDirs = {contractsDir};
    options.memoryLimitMB = silverMemory;
    if (!keepC.empty()) options.keepDir = keepC + "/fuzz";
    if (!llvm::sys::findProgramByName(options.cc)) {
      llvm::errs() << fatal << "--silver-fuzz-reach: cc not found\n";
      return pork::analysisFailed;
    }
    fuzzPtr = std::make_unique<pork::FuzzReachProver>(std::move(options), *inner);
    inner = fuzzPtr.get();
  }
  std::unique_ptr<pork::CompileCheckProver> checkPtr;
  if (silverCheckC) {  // SLV-170
    pork::CompileCheckProver::Options options;
    options.header = contractsDir + "/pork_fuzz.h";
    options.includeDirs = {contractsDir};
    options.memoryLimitMB = silverMemory;
    if (!llvm::sys::findProgramByName(options.cc)) {
      llvm::errs() << fatal << "--silver-check-c: cc not found\n";
      return pork::analysisFailed;
    }
    checkPtr = std::make_unique<pork::CompileCheckProver>(std::move(options), *inner);
    inner = checkPtr.get();
  }
  pork::IProver& prover = *inner;
  auto evaSummary = [&] {
    if (options.aiOutput) return;
    if (prepass)
      llvm::errs() << "pork: silver: prepass " << silverPrepass << " (proof programs): "
                   << prepass->confirmed.load() << " confirmed, " << prepass->proved.load() << " proved, "
                   << prepass->forwarded.load() << " forwarded, " << prepass->probes.load() << " probes\n";
    if (diamondSmt && diamondSmt->equalityQueries())
      llvm::errs() << "pork: diamond: Bitwuzla answered " << diamondSmt->equalityAnswers() << " of "
                   << diamondSmt->equalityQueries() << " equality queries; the rest went to SAT\n";
    if (portfolio && portfolio->arithmeticQueries())
      llvm::errs() << "pork: silver: auto: Bitwuzla selections for variable divisors or unsigned products: "
                   << portfolio->arithmeticQueries() << "\n";
    if (portfolio && portfolio->vectorBQueries())
      llvm::errs() << "pork: silver: auto: z3 answered " << portfolio->vectorBAnswers() << " of "
                   << portfolio->vectorBQueries() << " model B queries first; the rest went to SAT\n";
    if (portfolio)
      llvm::errs() << "pork: silver: auto: minisat-raw answered " << portfolio->retryAnswers()
                   << " of " << portfolio->retries() << " timed-out queries\n";
    if (gpuFirst)
      llvm::errs() << "pork: silver: OpenCL hunt: " << gpuFirst->found() << " confirmed by CBMC, "
                   << gpu->candidates.load() << " candidates, " << gpu->misses.load() << " misses, "
                   << gpu->unsupported.load() << " unsupported, " << gpu->unavailable.load() << " unavailable, "
                   << gpu->reused.load() << " kernel cache hits, " << gpu->nothing.load() << " without a check\n";
    if (huntFirstPtr && huntFirstPtr->programs() > 0)
      llvm::errs() << "pork: silver: hunt (" << huntPtr->huntRounds() << " iterations) found errors in "
                   << huntFirstPtr->found() << " of " << huntFirstPtr->programs() << " proof programs\n";
    if (evaFirstPtr && evaFirstPtr->programs() > 0)
      llvm::errs() << "pork: silver: eva (" << silverEvaOrder << ") ran on " << evaFirstPtr->evaRuns() << " of "
                   << evaFirstPtr->programs() << " proof programs; its proof was the answer for "
                   << evaFirstPtr->provedByEva() << "\n";
    if (fuzzPtr && fuzzPtr->tried() > 0)
      llvm::errs() << "pork: silver: random runs reached every marker in " << fuzzPtr->allReached() << " of "
                   << fuzzPtr->tried() << " reachability programs (the rest went to " << silverProver << ")\n";
  };
  unsigned jobs = silverJobs;
  if (jobs == 0) {
    jobs = std::max(1u, std::thread::hardware_concurrency());
    long pages = ::sysconf(_SC_PHYS_PAGES), page = ::sysconf(_SC_PAGE_SIZE);
    if (silverMemory != 0 && pages > 0 && page > 0) {
      unsigned long ramMB = static_cast<unsigned long>(pages) / (1024 * 1024 / static_cast<unsigned long>(page));
      jobs = static_cast<unsigned>(std::clamp<unsigned long>(ramMB * 3 / 4 / silverMemory, 1, jobs));
    }
  }
  if (!keepC.empty()) {  // --keep-c: programmen ska faktiskt skrivas
    std::string json;
    int rc = pork::analyse(source, trust, report, &prover, jobs, only, oracleMode(), flowOpt, !noWarnings,
                           silverFunctions, reasonsOut.empty() ? nullptr : &json, receiptPtr, silverBudget, {}, {}, {},
                           {}, silverViaEquivalentOpt, stack);
    evaSummary();
    report.finish();
    return writeReceiptFile(writeVerdicts(writeReasons(rc, json), verdictsFile), receiptPtr, contractHashes,
                            ownDefinedIn);
  }

  std::string dir = cacheDirectory();
  // --no-silver-cache reads nothing but saves proofs and findings (SLV-191).
  pork::CachingProver cached(prover, {dir, silverSlow, noSilverCache});
  pork::SilverPortfolio race;
  if (mode.racing) {
    const unsigned second = retrySeconds.getNumOccurrences() ? retrySeconds.getValue() : proverTimeout.getValue();
    pork::RaceOptions opts{mode.cbmcRacers, firstSeconds, second, vectorBound,
                             vectorGrowth, retryGrowth, silverBudget, raceOptions, {dir, silverSlow, noSilverCache}};
    if (mode.nativeRace)
      opts.observe = [&](const pork::FunctionFacts& f, unsigned stage, unsigned seconds) {
        return observeCpp(source, mode.cppModelPath, f, stage, seconds);
      };
    opts.standalone = nativeParticipant;
    opts.quiet = options.aiOutput;
    race = pork::silverRace(std::move(opts), cached, *gate);
  }
  std::string json;
  int rc = pork::analyse(source, trust, report, &cached, jobs, only, oracleMode(), flowOpt, !noWarnings,
                         silverFunctions, reasonsOut.empty() ? nullptr : &json, receiptPtr, silverBudget, race, observer, additional,
                         {}, silverViaEquivalentOpt, stack);
  evaSummary();
  if (!options.aiOutput) {
    if (gate && gate->racing && (cached.hits() + cached.misses())) llvm::errs() << "pork: silver: shared prechecks\n";
    if (noSilverCache) {
      if (cached.stored() > 0)
        llvm::errs() << "pork: silver: saved " << cached.stored() << " of " << cached.misses()
                     << " answers (" << dir << ")\n";
    } else if (cached.hits() + cached.misses() > 0)
      llvm::errs() << "pork: silver: " << cached.hits() << " of " << cached.hits() + cached.misses()
                   << " from cache (" << dir << ")\n";
  }
  printStandaloneSummary(standaloneProofs, options);
  report.finish();  // SLV-89: raden om funktionerna utan svar står sist
  return writeReceiptFile(writeVerdicts(writeReasons(rc, json), verdictsFile), receiptPtr, contractHashes,
                            ownDefinedIn);
}

int run(int argc, const char** argv, pork::shield::Run* delivery) {
  const std::string brand = programBrand(argc, argv);
  const std::string overview = brand + ": proves properties of C++ functions from Stone through Diamond\n"
      "       pork file.cpp checks Stone and declared Bronze dependencies without a prover\n"
      "       pork --all file.cpp also tries Silver, Gold and Diamond where applicable\n"
      "       pork --shield=DIR [--shield-json] [--silver, --gold or --diamond] checks a Shield delivery\n";
  const ContractsDir contractsDirs = findContractsDir(argc > 0 ? argv[0] : "pork");
  const std::string& contractsDir = contractsDirs.found;
  llvm::cl::SetVersionPrinter([brand, contractsDir](llvm::raw_ostream& out) {
    out << brand << ' ' << PORK_VERSION << '\n' << "built with " << clang::getClangFullVersion() << '\n'
        << "contracts " << (contractsDir.empty() ? "not found" : contractsDir) << '\n';
  });
  if (auto result = printStandaloneInfo(argc, argv)) return *result;
  // --color: LLVM registrerar ett eget `color` (true/false, för sina egna
  // diagnoser). Porks ersätter det och skapas först här, efter LLVM:s.
  if (auto& registered = llvm::cl::getRegisteredOptions(); registered.count("color") != 0)
    registered["color"]->removeArgument();
  RunOptions options;
  auto parser = options.parse(argc, argv, overview);
  if (!parser) {
    llvm::errs() << parser.takeError();
    return pork::analysisFailed;
  }
  if (!options.applyDefaults(delivery)) return pork::analysisFailed;
  if (!validateRunOptions(options)) return pork::analysisFailed;
  // no-color.org: NO_COLOR satt och inte tom stänger av färgen, utom med --color=always.
  const char* noColor = std::getenv("NO_COLOR");
  bool colorAllowed = options.colorOpt == "always" || (options.colorOpt == "auto" && (noColor == nullptr || *noColor == '\0'));
  auto colorFor = [&](int fd) { return colorAllowed && (options.colorOpt == "always" || isatty(fd) != 0); };
  pork::VerdictStyle style = options.verdictOpt == "emoji"  ? pork::VerdictStyle::emoji
                             : options.verdictOpt == "word" ? pork::VerdictStyle::word
                                                    : pork::VerdictStyle::both;
  // Ett meddelande från pork som avbryter körningen: `pork: `, med färg `💥 pork: `.
  const std::string fatal = pork::TextReport::porkPrefix(colorFor(2), style);


  auto validated = validateProofOptions(options, fatal);
  if (!validated) return pork::analysisFailed;
  const ProofOptions& mode = *validated;
  RunInputs inputs;
  if (!prepareRunInputs(inputs, fatal)) return pork::analysisFailed;
  auto& trust = inputs.trust;
  pork::ReceiptOut* receiptPtr = inputs.receiptOutData ? &*inputs.receiptOutData : nullptr;
  pork::ClangFactsSource source(parser->getCompilations(), parser->getSourcePathList(),
                                PORK_CLANG_RESOURCE_DIR, trust,
                                silverOpt && !mode.standalone ? std::optional(pork::TranslateOptions{vectorBound, vectorGrowth, silverStrict, silverCounterexample, unwind, maxArrayUnwind, silverProver != "esbmc", nullptr, !receiptOut.empty(), goldOpt, silverAccumulatorInduction, silverLoopGenerator.getValue(), silverSliceInduction, silverFindBound, silverSmallWitness, silverPrepass == "interval" || silverPrepass == "quick", mode.racing && retryGrowth != vectorGrowth ? retryGrowth.getValue() : 0, nullptr, silverProver == "esbmc", nullptr, &inputs.receiptExits, heapOpt.getValue()})
                                          : std::nullopt,
                                std::move(inputs.loans), analysisJobs());
  source.stoneStrict = stoneStrict;
  source.linkNames = !inputs.stack.dir.empty();
  // SLV-251: Z is 0 only when every unit is built without the red zone.
  if (source.linkNames) {
    bool noRedZone = !parser->getSourcePathList().empty();
    for (const std::string& file : parser->getSourcePathList()) {
      auto commands = parser->getCompilations().getCompileCommands(file);
      if (commands.empty()) noRedZone = false;
      for (const auto& command : commands) {
        // The last of -mred-zone and -mno-red-zone decides.
        auto last = std::ranges::find_if(command.CommandLine.rbegin(), command.CommandLine.rend(),
                                         [](const std::string& a) { return a == "-mred-zone" || a == "-mno-red-zone"; });
        if (last == command.CommandLine.rend() || *last != "-mno-red-zone") noRedZone = false;
      }
    }
    if (noRedZone) inputs.stack.target.redZone = 0;
  }
  // Resolve Clang's colour setting after TOML and response files too.
  if (options.colorOpt != "auto" || !colorAllowed) source.forceDiagnosticColor = colorAllowed;
  std::vector<std::string> only;
  for (const std::string& d : onlyDirs) {
    llvm::SmallString<256> abs(d);
    if (!llvm::sys::fs::is_directory(abs)) {
      llvm::errs() << fatal << "--only " << d << ": not a directory\n";
      return pork::analysisFailed;
    }
    llvm::sys::fs::make_absolute(abs);
    llvm::sys::path::remove_dots(abs, /*remove_dot_dot=*/true);
    only.emplace_back(abs);
  }
  source.receiptOut = receiptPtr;
  source.collectNative = mode.nativeProof || mode.nativeRacer;
  source.collectCpp = mode.cppEnabled;
  source.cppProve = cppProve;
  if (cppSlice) source.cppSlice.insert(silverFunctions.begin(), silverFunctions.end());
  source.forDelivery = delivery != nullptr;
  std::ostringstream quiet;
  pork::shield::Report report(delivery ? quiet : std::cout, std::cerr, colorFor(1), colorFor(2), style);
  report.delivery = delivery;
  report.source = &source;
  report.setAiOutput(options.aiOutput);
  report.setSummary(options.summaryOpt != "no");
  report.setUnits(options.summaryOpt == "units");
  report.setSilver(silverOpt && !mode.nativeOnly);
  report.setInductionStats(silverInductionStats.getNumOccurrences() ? silverInductionStats.getValue()
                           : !options.aiOutput && (silverSliceInduction || silverAccumulatorInduction || silverLoopGenerator != "off" ||
                                          silverPrepass == "interval" || silverPrepass == "quick"));
  report.setProver(silverProver);
  report.setAllocation(allocationOpt);
  report.setHeap(heapOpt);
  report.setGold(goldOpt);
  report.setDiamond(diamondOpt);
  {
    const char* term = std::getenv("TERM");
    bool dumb = term != nullptr && std::string_view(term) == "dumb";
    // auto: a terminal that may get escape sequences (not --color=never or NO_COLOR).
    bool showProgress =
        options.progressOpt == "yes" || (options.progressOpt == "auto" && isatty(2) != 0 && colorFor(2) && !dumb);
    report.setProgress(showProgress);
    // clang's warnings would otherwise land on the progress line. Without
    // it they go to stderr as clang writes them, as before.
    if (showProgress)
      source.setDiagnostics([&report](const std::string& text) { report.compilerOutput(text); },
                            llvm::errs().has_colors());
  }
  source.setProgress([&report](std::size_t done, std::size_t total, const std::string& file) {
    report.progress("files analysed, last " + report.displayPath(file), done, total);
  });
  report.setFullAssumptions(options.assumptionsOpt == "full");
  std::ofstream verdictsFile;
  if (!verdictsOut.empty()) {
    verdictsFile.open(verdictsOut.getValue());
    if (!verdictsFile) {
      llvm::errs() << "error: --verdicts-out=" << verdictsOut << ": cannot open the file\n";
      return pork::analysisFailed;
    }
    report.setVerdictsOut(&verdictsFile);
  }
  report.setHints(options.hintsOpt == "yes");
  report.setAllFindings(options.silverFindingsOpt == "all");
  {
    // Sökvägen som den gavs (`main.cpp:25:5:`), inte den absoluta som clang
    // arbetar med; annan fil under arbetskatalogen relativt den.
    llvm::SmallString<256> cwd;
    if (!llvm::sys::fs::current_path(cwd)) {
      std::map<std::string, std::string> given;
      for (const std::string& path : parser->getSourcePathList()) {
        llvm::SmallString<256> abs(path);
        if (!llvm::sys::path::is_absolute(abs)) {
          abs = cwd;
          llvm::sys::path::append(abs, path);
        }
        llvm::sys::path::remove_dots(abs, /*remove_dot_dot=*/true);
        given.emplace(std::string(abs), path);
      }
      report.setPaths(std::string(cwd), std::move(given));
    }
  }
  std::function<void(const pork::FunctionFacts&)> observer;
  if (mode.nativeOnly || cppObserver) observer = [&](const pork::FunctionFacts& f) {
    unsigned seconds = proverTimeout;
    if (silverBudget && (!seconds || silverBudget < seconds)) seconds = silverBudget;
    llvm::outs().flush();
    std::cout.flush();
    llvm::errs() << observeCpp(source, mode.cppModelPath, f, 1, seconds) << "\n";
  };
  pork::AdditionalProof additional;
  if (cppProve) additional = [&](const pork::FunctionFacts& f) -> std::expected<std::string, std::string> {
    auto it = source.cppProbes.find(f.usr);
    if (it == source.cppProbes.end() || it->second.integerProgram.empty())
      return std::unexpected("cannot translate to the ESBMC C++ integer fragment");
    unsigned seconds = proverTimeout;
    if (silverBudget && (!seconds || silverBudget < seconds)) seconds = silverBudget;
    bool witnessed = false;
    std::vector<std::string> flags;
    if (silverStrict) flags.emplace_back("--unsigned-overflow-check");
    auto result = pork::runCppProbe(it->second.integerProgram, flags, 1, seconds, silverMemory,
                                    &witnessed, it->second.paths, vectorBound);
    if (!witnessed) return std::unexpected("prover failed: ESBMC C++: " + result);
    if (it->second.vectorSizes) return "ESBMC C++ also checked integers and vector sizes only";
    return "also proved by ESBMC C++ (integers)";
  };
  // Standalone proofs have a cache of their own below that directory. No
  // other saved answer is read as one. --no-silver-cache reads nothing and
  // still saves a complete proof.
  pork::esbmc_cpp::ProofCache standaloneProofs({mode.nativeProof || mode.nativeRacer ? cacheDirectory() : std::string(), noSilverCache});
  // The question for a function inside the native integer domain: no
  // preconditions and one unconditional return. The adapter witnesses
  // completion of the exact safety program, hence also an admitted input.
  auto askNative = [&](const pork::NativeIntegerPlan& plan, unsigned seconds) {
    namespace cpp = pork::esbmc_cpp;
    cpp::Query query;
    query.program = plan.safety.program;
    for (const auto& marker : plan.safety.markers) query.expectedAssertions.push_back(marker.label);
    cpp::Options options;
    options.timeoutSeconds = seconds;
    options.memoryLimitMB = silverMemory;
    cpp::ProofContext context{plan.domain, plan.generator, plan.target, plan.buildChoices};
    return cpp::ask(query, options, context, standaloneProofs);
  };
  auto nativeFinding = [](const pork::NativeIntegerPlan& plan, const pork::esbmc_cpp::Result& result) {
    std::string detail = "unconfirmed arithmetic violation in the generated program";
    for (const auto& property : result.findings)
      for (const auto& marker : plan.safety.markers)
        if (property.description == marker.label && property.line == marker.line)
          detail = "unconfirmed violation of " + marker.condition;
    return detail;
  };
  // The preference orders a later run with several participants. It is
  // never read as a proof.
  const std::string nativeWinner = "esbmc-cpp-native:" + pork::esbmc_cpp::Options{}.solver;
  auto winnerPreference = [&](const pork::FunctionFacts& f) {
    return pork::esbmc_cpp::WinnerPreference({standaloneProofs.dir(), noSilverCache}, f.path.empty() ? f.file : f.path, f.usr);
  };
  const char* nativeNote = "ESBMC C++ native (Bitwuzla), safety proved and return witnessed";
  pork::StandaloneProof independent;
  if (mode.nativeProof) independent = [&](const pork::FunctionFacts& f) -> std::expected<pork::StandaloneEvidence, std::string> {
    namespace cpp = pork::esbmc_cpp;
    auto it = source.nativeDecisions.find(f.usr);
    if (it == source.nativeDecisions.end()) return std::unexpected("cannot translate: no native integer plan");
    if (!it->second) return std::unexpected("cannot translate: native integer domain: " + it->second.error());
    unsigned seconds = proverTimeout;
    if (silverBudget && (!seconds || silverBudget < seconds)) seconds = silverBudget;
    auto [result, fromCache] = askNative(*it->second, seconds);
    // This mode has one participant and does not read the preference.
    if (result.proved() && !fromCache) (void)winnerPreference(f).save(nativeWinner);
    if (!result.proved()) {
      std::string kind = result.status == cpp::Status::interrupted ? cpp::name(result.interruption)
                                                                  : cpp::name(result.status);
      std::string detail = result.detail;
      if (result.interruption == cpp::Interruption::budget || result.interruption == cpp::Interruption::timeout) {
        const bool budget = silverBudget && silverBudget == seconds;
        const bool timeout = proverTimeout && proverTimeout == seconds;
        kind = budget ? "budget" : "timeout";
        const char* flags = budget && timeout ? "--silver-budget and --silver-timeout"
                                             : budget ? "--silver-budget" : "--silver-timeout";
        detail = "shared proof limit reached after " + std::to_string(seconds) +
                 " s (raise " + flags + ")";
      }
      if (result.status == cpp::Status::suspectedFinding) detail = nativeFinding(*it->second, result);
      return std::unexpected("prover failed: ESBMC C++ native: " + kind + ": " + detail);
    }
    return pork::StandaloneEvidence{nativeNote};
  };
  std::optional<pork::StandaloneRacer> nativeParticipant;
  if (mode.nativeRacer) {
    std::vector<std::string> winnerNames{nativeWinner};
    for (const auto& solver : mode.cbmcRacers) winnerNames.push_back("cbmc:" + solver);
    nativeParticipant = pork::StandaloneRacer{
        "esbmc-cpp-native",
        [&](const pork::FunctionFacts& f) {
          auto it = source.nativeDecisions.find(f.usr);
          return it != source.nativeDecisions.end() && it->second.has_value();
        },
        [&](const pork::FunctionFacts& f, unsigned seconds) -> pork::StandaloneAttempt {
          namespace cpp = pork::esbmc_cpp;
          using Outcome = pork::StandaloneAttempt::Outcome;
          const auto& plan = *source.nativeDecisions.at(f.usr);
          // A saved complete proof of exactly this question answers at once.
          auto result = askNative(plan, seconds).result;
          if (result.proved()) return {Outcome::proved, nativeNote};
          if (result.status == cpp::Status::suspectedFinding) return {Outcome::inconclusive, nativeFinding(plan, result)};
          if (result.status != cpp::Status::interrupted)
            return {Outcome::inconclusive, std::string(cpp::name(result.status)) + ": " + result.detail};
          // More memory is not available in a later round.
          return {result.interruption == cpp::Interruption::memory ? Outcome::inconclusive : Outcome::stopped,
                  cpp::name(result.interruption)};
        },
        [&, names = std::move(winnerNames)](const pork::FunctionFacts& f) {
          return winnerPreference(f).read(names) == nativeWinner;
        },
        [&](const pork::FunctionFacts& f, const std::string& winner) {
          return winnerPreference(f).save(winner == "esbmc-cpp-native" ? nativeWinner : winner);
        }};
  }
  AnalysisRun analysis{source, trust, report, only, inputs.receipts, receiptPtr, verdictsFile, options, mode,
                       contractsDirs, fatal, argv[0], delivery, standaloneProofs, observer, inputs.stack};
  if (!silverOpt || mode.standalone) return analysis.runStoneOrNative(independent);
  return analysis.runSilver(additional, nativeParticipant);
}
}  // namespace
