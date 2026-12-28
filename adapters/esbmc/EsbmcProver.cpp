#include "EsbmcProver.hpp"

#include "ProverProcess.hpp"

#include <llvm/ADT/StringExtras.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Program.h>
#include <llvm/Support/raw_ostream.h>

#include <algorithm>
#include <optional>
#include <set>

namespace pork {

namespace {

using process::TempFile;

// CBMC:s inbyggda funktioner i pork:s C-program och kontrakt, mappade till ESBMC.
constexpr const char* kCompat = R"(/* pork: CBMC builtins mapped to ESBMC */
/* Heap inputs are malloc byte arrays. For static storage count the enclosing
   object, including any fields following an initial array member. */
#define PORK_ESBMC_BYTES(p) (__ESBMC_is_dynamic[__ESBMC_POINTER_OBJECT(p)] ? \
  __ESBMC_get_object_size(p) : __builtin_object_size(p, 0))
#define PORK_ESBMC_HAVOC_SPAN(p, n, value) do { \
  if (__ESBMC_POINTER_OFFSET(p) == 0 && PORK_ESBMC_BYTES(p) == (n) * sizeof(*(p))) \
    __ESBMC_havoc_object(p); \
  else \
    for (unsigned long pork_j = 0; pork_j < (n); ++pork_j) (p)[pork_j] = (value); \
} while (0)
#define __CPROVER_assert(c, msg) __ESBMC_assert((c), (msg))
#define __CPROVER_assume(c) __ESBMC_assume(c)
/* Names an input in a counterexample trace (the DIA-8 round harnesses);
   nothing for ESBMC to evaluate. */
#define __CPROVER_input(label, ...) ((void)0)
#define __CPROVER_isnanf(x) __builtin_isnan(x)
#define __CPROVER_isinff(x) __builtin_isinf(x)
#define __CPROVER_isnand(x) __builtin_isnan(x)
#define __CPROVER_isinfd(x) __builtin_isinf(x)
#define __CPROVER_isnanld(x) __builtin_isnan(x)
#define __CPROVER_isinfld(x) __builtin_isinf(x)
)";

// Flaggorna till esbmc (följt av antalet varv för --unwind).
// --multi-property checks each assertion on its own, so that every failing
// one is listed; a program whose assertions all hold is proved in one
// query without it, often much faster (an erase loop: 1 s against 20 s).
// prove() runs without it first and repeats with it only when that run
// does not prove the program.
constexpr const char* kFlags[] = {"--function",     "pork_harness",     "--overflow-check", "--nan-check",
                                  "--ub-shift-check", "--multi-property", "--quiet",          "--unwind"};
// SLV-101: native SMT floating point can collapse distinct NaN bit
// patterns. The C translation uses memcpy for bit_cast and byte copies.
// The sign contracts do their copies in std.c, outside the harness.
bool observesFloatBits(llvm::StringRef program) {
  return program.contains("std__signbit__") || program.contains("std__copysign__") ||
         (program.contains("memcpy(") && (program.contains("float") || program.contains("double")));
}

constexpr const char* kMultiProperty = "--multi-property";

// The model's limits as assumptions only: a run with it finds errors of the
// program within the model, and its proof proves nothing.
constexpr const char* kLimitsAssumed = "PORK_LIMIT(c,m)=__ESBMC_assume(c)";

constexpr const char* kSolvers[] = {"bitwuzla", "z3", "boolector", "cvc5", "yices", "mathsat"};

// ESBMC:s namn på operationer -> pork:s (CBMC:s) ordalydelse.
std::optional<std::string> floatOp(llvm::StringRef op) {
  if (op == "ieee_add") return "addition";
  if (op == "ieee_sub") return "subtraction";
  if (op == "ieee_mul") return "multiplication";
  if (op == "ieee_div") return "division";
  return std::nullopt;
}

std::optional<std::string> signedOp(llvm::StringRef op) {
  if (op == "add") return "+";
  if (op == "sub") return "-";
  if (op == "mul") return "*";
  if (op == "div") return "/";
  if (op == "mod") return "%";
  if (op == "neg") return "unary minus";
  return std::nullopt;
}

}  // namespace

EsbmcProver::EsbmcProver(Options options) : options_(std::move(options)) {}

bool EsbmcProver::knownSolver(const std::string& solver) {
  for (const char* s : kSolvers)
    if (solver == s) return true;
  return false;
}

std::string EsbmcProver::normalize(llvm::StringRef d, unsigned unwind, bool strict) {
  if (d.starts_with("undefined behavior on shift operation") || d == "arithmetic overflow on shl")
    return "shift distance, operand or result out of range";
  llvm::StringRef rest = d;
  if (rest.consume_front("arithmetic overflow on floating-point ")) {
    if (auto op = floatOp(rest)) return "arithmetic overflow on floating-point " + *op;
  } else if (rest.consume_front("arithmetic overflow on ")) {
    if (auto op = signedOp(rest)) return std::string("arithmetic overflow on ") + (strict ? "integer " : "signed ") + *op;
  } else if (rest.consume_front("NaN on ")) {
    if (auto op = floatOp(rest)) return "NaN on " + *op;
  } else if (d == "dereference failure: NULL pointer") {
    return "dereference failure: pointer NULL";
  } else if (d.starts_with("unwinding assertion loop")) {
    return loopBoundFailure(unwind);
  }
  return d.str();
}

ProofResult EsbmcProver::parseOutput(llvm::StringRef output, int exitCode, unsigned unwind,
                                     unsigned memoryLimitMB, bool strict) {
  std::vector<ProofFailure> failures;
  std::set<std::string> missing;
  std::string undecided;  // första egenskap som varken är PASSED eller FAILED
  std::string errorLine;  // första felrad, för felmeddelandet
  bool successful = false, failed = false, inResults = false;
  std::string file;

  llvm::SmallVector<llvm::StringRef> lines;
  output.split(lines, '\n');
  for (llvm::StringRef raw : lines) {
    llvm::StringRef line = raw.rtrim();
    if (llvm::StringRef name = line; name.consume_front("WARNING: no body for function ")) {
      name = name.trim();
      if (missing.insert(name.str()).second)
        failures.push_back(ProofFailure{"no body for callee " + name.str(), "", 0, name.str()});
      continue;
    }
    if (line == "VERIFICATION SUCCESSFUL") successful = true;
    if (line == "VERIFICATION FAILED") failed = true;
    if (errorLine.empty() && (line.starts_with("ERROR:") || line.contains(" error: "))) errorLine = line.str();
    if (line == "** Results:") {
      inResults = true;
      continue;
    }
    if (!inResults) continue;
    if (line.empty()) {
      inResults = false;
      continue;
    }
    if (!line.starts_with(" ")) {  // "<fil>, function <namn>"
      file = line.rsplit(", function ").first.str();
      continue;
    }
    // "  FAILED       [id]  line 69  beskrivning"
    llvm::StringRef body = line.trim();
    auto [status, afterStatus] = body.split(" [");
    status = status.trim();
    auto [id, afterId] = afterStatus.split(']');
    llvm::StringRef rest = afterId.trim();
    // Ibland följer villkoret på ESBMC:s egna kontroller: "... ieee_add
    // [isinf(a.x) || ...]". Inte på ett assert (id "<fn>.assertion.<n>"): där
    // är texten porks meddelande, som får innehålla hakparenteser.
    if (!id.contains(".assertion.") && rest.ends_with("]"))
      if (std::size_t open = rest.find(" ["); open != llvm::StringRef::npos) rest = rest.take_front(open);
    unsigned lineNo = 0;
    if (rest.consume_front("line")) {
      rest = rest.ltrim();
      auto [num, desc] = rest.split(' ');
      num.getAsInteger(10, lineNo);
      rest = desc.trim();
    }
    if (status == "PASSED") continue;
    if (status != "FAILED") {
      if (undecided.empty()) undecided = "'" + rest.str() + "' (status " + status.str() + ")";
      // PR4 (granskning 2026-12-04): en oavgjord pork-markör är inget besked.
      if (rest.starts_with("pork: ") || rest.starts_with("pork flow oracle"))
        return std::unexpected(ProverError{"esbmc could not decide '" + rest.str() + "' (status " + status.str() + ")"});
      continue;
    }
    failures.push_back(ProofFailure{normalize(rest, unwind, strict), file, lineNo, ""});
    failures.back().proverUnwind = rest.starts_with("unwinding assertion loop");
  }

  // ESBMC listar ofta sina egna kontroller (arraygränser, överspill) före
  // pork:s kontrakt på samma rad. Kontraktet säger mer om orsaken och kommer
  // först hos CBMC; saknade kroppar ligger kvar allra först.
  std::stable_partition(failures.begin(), failures.end(), [](const ProofFailure& f) {
    llvm::StringRef d(f.description);
    return !f.missingFunction.empty() || d.starts_with("precondition of ") || d.starts_with("postcondition of ") ||
           d.starts_with("invariant of ") || d.starts_with("relies on ") || d.starts_with("pork: ");
  });

  // Fynd 7 (granskning av bevisarna 2026-12-04): FAILED först; ett bevis
  // kräver att ingen felrad står i utdatan.
  if (failed) {
    if (failures.empty())
      return std::unexpected(ProverError{"esbmc reported VERIFICATION FAILED but no failed property"});
    return failures;
  }
  if (successful && exitCode == 0 && errorLine.empty()) {
    if (!undecided.empty()) return std::unexpected(ProverError{"esbmc could not decide " + undecided});
    return failures;  // bara saknade kroppar, eller tomt = bevisat
  }
  if (memoryLimitMB != 0 && exitCode != 0 && exitCode != 1 && errorLine.empty())
    return std::unexpected(ProverError{"esbmc failed (exit " + std::to_string(exitCode) +
                                           "), probably out of memory at " + std::to_string(memoryLimitMB) +
                                           " MB (raise --silver-memory)",
                                       false, 0, memoryLimitMB});
  return std::unexpected(ProverError{"esbmc gave no result (exit " + std::to_string(exitCode) + ")" +
                                     (errorLine.empty() ? "" : ": " + errorLine)});
}

std::string EsbmcProver::configuration() const {
  std::call_once(configured_, [&] {
    std::string out = "esbmc " + process::versionOf(options_.esbmc);
    for (const char* f : kFlags) out += std::string(" ") + f;
    out += " " + std::to_string(options_.proverUnwind()) + " --" + options_.solver;
    out += " (--fp2bv for floating byte copies and sign contracts)";
    out += " (first without --multi-property, complete reach required)";
    out += " (a timed-out listing whose first finding is a model limit: once more with the limits assumed)";
    out += " (loops first with PORK_CAP + 1 rounds)";  // SLV-81: the short pass
    if (options_.proverUnwind() != options_.unwind) out += " (pork " + std::to_string(options_.unwind) + ")";
    if (options_.strict) out += " --unsigned-overflow-check";
    out += "\n";  // tids- och minnesgränsen ingår inte (SLV-99)
    out += kCompat;
    out += process::contractSources(options_.contracts, options_.includeDirs);  // PR1
    configuration_ = out;
  });
  return configuration_;
}

ProofResult EsbmcProver::prove(const std::string& program) {
  auto esbmc = llvm::sys::findProgramByName(options_.esbmc);
  if (!esbmc) return std::unexpected(ProverError{"esbmc not found (" + options_.esbmc + ")"});

  TempFile source, compat, output, errors;
  if (auto r = process::writeProgram(source, program, options_.keepDir, count_); !r) return std::unexpected(r.error());
  if (auto r = process::makeTemp(compat, "h"); !r) return std::unexpected(ProverError{r.error()});
  if (auto r = process::makeTemp(output, "txt"); !r) return std::unexpected(ProverError{r.error()});
  if (auto r = process::makeTemp(errors, "stderr"); !r) return std::unexpected(ProverError{r.error()});
  {
    std::error_code ec;
    llvm::raw_fd_ostream os(compat.path, ec);
    if (ec) return std::unexpected(ProverError{"cannot write " + compat.path.str().str() + ": " + ec.message()});
    os << kCompat;
  }

  std::string unwind = std::to_string(std::max(options_.proverUnwind(), programRounds(program)));
  // SLV-81: the short pass, with esbmc's unwinding assertions (on by default).
  unsigned shortRounds = shortPassRounds(program, options_.unwind, options_.proverUnwind());
  std::string shortUnwind = std::to_string(shortRounds);
  std::string solver = "--" + options_.solver;
  std::vector<llvm::StringRef> args{*esbmc, "--include-file", compat.path, source.path};
  for (const auto& c : options_.contracts) args.push_back(c);
  for (const auto& d : options_.includeDirs) {
    args.push_back("-I");
    args.push_back(d);
  }
  for (const char* a : kFlags) args.push_back(a);
  args.push_back(unwind);
  args.push_back(solver);
  if (observesFloatBits(program)) args.push_back("--fp2bv");
  // SLV-2: the flag as the C frontend takes it, so that the parsed program has an unsigned char
  if (charUnsigned(program)) args.push_back("-funsigned-char");
  if (options_.strict) args.push_back("--unsigned-overflow-check");

  std::optional<llvm::StringRef> redirects[] = {std::nullopt, llvm::StringRef(output.path),
                                                llvm::StringRef(errors.path)};
  auto once = [&](bool multi, bool quick = false, bool limitsAssumed = false) -> ProofResult {
    std::vector<llvm::StringRef> a;
    for (llvm::StringRef x : args)
      if (multi || x != kMultiProperty) a.push_back(x);
    if (limitsAssumed) {
      a.push_back("-D");
      a.push_back(kLimitsAssumed);
    }
    if (quick)  // the rounds follow --unwind
      if (auto at = std::find(a.begin(), a.end(), llvm::StringRef("--unwind")); at != a.end() && at + 1 != a.end())
        at[1] = shortUnwind;
    // The redirection does not truncate: empty the files of an earlier run.
    for (const TempFile* f : {&output, &errors}) {
      std::error_code ec;
      llvm::raw_fd_ostream(f->path, ec);
    }
    auto run = process::run("esbmc", *esbmc, a, redirects, {options_.timeoutSeconds, options_.memoryLimitMB, process::proofLabel(program)});
    if (!run) return std::unexpected(run.error());
    auto text = process::readOutputs(output, errors);
    if (!text) return std::unexpected(ProverError{"cannot read esbmc output"});
    return parseOutput(*text, *run, options_.unwind, options_.memoryLimitMB, options_.strict);
  };
  if (shortRounds != 0) {
    ProofResult quick = once(false, true);
    if (quick && quick->empty()) return quick;
    if (!quick && quick.error().timedOut) return quick;
  }
  // One query first: no failure means every assertion holds. A failure, a
  // limit or an error is decided by the run that lists them all.
  ProofResult single = once(false);
  if (single && single->empty()) return single;
  if (!single && single.error().timedOut) return single;
  ProofResult all = once(true);
  // A single counterexample is a finding, but a partial list of reached
  // markers says nothing about the missing ones. Preserve the limit.
  if (program.starts_with("#define PORK_REACH_")) return all;
  if (!all && hitLimit(all.error()) && single && !single->empty()) {
    // The single counterexample is whichever esbmc found first. When it is
    // only where the model ends, look once more for an error of the program
    // with the model's limits assumed: an error comes before a limit.
    if (!llvm::all_of(*single, [](const ProofFailure& f) { return modelFinding(f.description); })) return single;
    ProofResult errors = once(false, false, true);
    if (!errors) return single;
    std::vector<ProofFailure> found;
    for (const ProofFailure& f : *errors)
      if (!modelFinding(f.description)) found.push_back(f);
    if (found.empty()) return single;
    found.insert(found.end(), single->begin(), single->end());
    return found;
  }
  return all;
}

}  // namespace pork
