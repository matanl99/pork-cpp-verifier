#include "EsbmcProver.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <llvm/ADT/SmallString.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Program.h>
#include <llvm/Support/raw_ostream.h>

using pork::EsbmcProver;
using pork::ProofFailure;

namespace {

constexpr unsigned kUnwind = 64;
constexpr unsigned kMemory = 4096;

// Utdrag ur riktig esbmc 8.6-utdata (--multi-property --quiet).
constexpr const char* kFailed = R"(Starting Bounded Model Checking
** Results:
/src/corpus/20_silver.cpp, function f_vadd__entry
  FAILED       [f_vadd__entry.arithmetic-overflow.1]  line 69  arithmetic overflow on floating-point ieee_add
  PASSED       [f_vadd__entry.nan.1]                  line 69  NaN on ieee_add
  FAILED       [f_vadd__entry.arithmetic-overflow.2]  line 70  arithmetic overflow on add

** 2 of 3 properties failed, 1 passed

VERIFICATION FAILED
ESBMC version 8.6.0 64-bit x86_64 linux
)";

}  // namespace

TEST(EsbmcProver, SuccessWithoutTableIsProved) {
  auto r = EsbmcProver::parseOutput("Generated 0 VCC(s)\n\nVERIFICATION SUCCESSFUL\n", 0, kUnwind, kMemory);
  ASSERT_TRUE(r.has_value());
  EXPECT_TRUE(r->empty());
}

TEST(EsbmcProver, FailedPropertiesAreReportedInPorksWording) {
  auto r = EsbmcProver::parseOutput(kFailed, 1, kUnwind, kMemory);
  ASSERT_TRUE(r.has_value());
  ASSERT_EQ(r->size(), 2u);
  EXPECT_EQ((*r)[0], (ProofFailure{"arithmetic overflow on floating-point addition", "/src/corpus/20_silver.cpp", 69, ""}));
  EXPECT_EQ((*r)[1], (ProofFailure{"arithmetic overflow on signed +", "/src/corpus/20_silver.cpp", 70, ""}));
}

// ESBMC antar ett godtyckligt värde för en funktion utan kropp och kan då
// säga SUCCESSFUL. Det får aldrig bli ett bevis.
TEST(EsbmcProver, TrailingConditionIsDropped) {
  auto r = EsbmcProver::parseOutput(
      "** Results:\nf.cpp, function g\n  FAILED  [g.o.1]  line 3  arithmetic overflow on floating-point ieee_add "
      "[isinf(a.x) || !(isinf(IEEE_ADD(a.x, b.x)))]\n\nVERIFICATION FAILED\n",
      1, kUnwind, kMemory);
  ASSERT_TRUE(r.has_value());
  ASSERT_EQ(r->size(), 1u);
  EXPECT_EQ((*r)[0].description, "arithmetic overflow on floating-point addition");
}

// Ett assert bär porks meddelande, som får sluta med hakparenteser.
TEST(EsbmcProver, AssertionKeepsItsBrackets) {
  auto r = EsbmcProver::parseOutput(
      "** Results:\nf.cpp, function g\n  FAILED  [g.assertion.1]  line 3  result in [begin(), end()]\n"
      "\nVERIFICATION FAILED\n",
      1, kUnwind, kMemory);
  ASSERT_TRUE(r.has_value());
  ASSERT_EQ(r->size(), 1u);
  EXPECT_EQ((*r)[0].description, "result in [begin(), end()]");
}

TEST(EsbmcProver, PorkContractsComeBeforeEsbmcsOwnChecks) {
  auto r = EsbmcProver::parseOutput(
      "** Results:\nf.cpp, function g\n"
      "  FAILED  [g.bounds.1]     line 24  dereference failure: array bounds violated\n"
      "  FAILED  [g.assertion.1]  line 24  precondition of 'std::vector::operator[]'\n"
      "\nVERIFICATION FAILED\n",
      1, kUnwind, kMemory);
  ASSERT_TRUE(r.has_value());
  ASSERT_EQ(r->size(), 2u);
  EXPECT_EQ((*r)[0].description, "precondition of 'std::vector::operator[]'");
}

TEST(EsbmcProver, MissingBodyIsAFailureEvenWhenSuccessful) {
  auto r = EsbmcProver::parseOutput(
      "WARNING: no body for function external\nWARNING: no body for function external\n\nVERIFICATION SUCCESSFUL\n", 0,
      kUnwind, kMemory);
  ASSERT_TRUE(r.has_value());
  ASSERT_EQ(r->size(), 1u);
  EXPECT_EQ((*r)[0].missingFunction, "external");
}

TEST(EsbmcProver, UndecidedPropertyWithoutFailureIsAnError) {
  auto r = EsbmcProver::parseOutput(
      "** Results:\nf.c, function g\n  UNKNOWN      [g.assertion.1]  line 3  x > 0\n\nVERIFICATION SUCCESSFUL\n", 0,
      kUnwind, kMemory);
  ASSERT_FALSE(r.has_value());
  EXPECT_NE(r.error().message.find("could not decide 'x > 0'"), std::string::npos);
}

TEST(EsbmcProver, FailedVerdictWithoutFailedPropertyIsAnError) {
  EXPECT_FALSE(EsbmcProver::parseOutput("VERIFICATION FAILED\n", 1, kUnwind, kMemory).has_value());
}

TEST(EsbmcProver, ParseErrorIsReported) {
  auto r = EsbmcProver::parseOutput("bad.c:1:31: error: use of undeclared identifier 'syntax'\n", 6, kUnwind, kMemory);
  ASSERT_FALSE(r.has_value());
  EXPECT_NE(r.error().message.find("undeclared identifier"), std::string::npos);
  EXPECT_FALSE(r.error().timedOut);
}

TEST(EsbmcProver, SilentCrashUnderMemoryLimitSuggestsMoreMemory) {
  auto r = EsbmcProver::parseOutput("Starting Bounded Model Checking\n", 134, kUnwind, kMemory);
  ASSERT_FALSE(r.has_value());
  EXPECT_NE(r.error().message.find("--silver-memory"), std::string::npos);
}

TEST(EsbmcProver, NormalizesEsbmcDescriptions) {
  EXPECT_EQ(EsbmcProver::normalize("arithmetic overflow on floating-point ieee_div", 8),
            "arithmetic overflow on floating-point division");
  EXPECT_EQ(EsbmcProver::normalize("arithmetic overflow on neg", 8), "arithmetic overflow on signed unary minus");
  // --silver-strict: ESBMC säger inte om operanden var signed eller unsigned.
  EXPECT_EQ(EsbmcProver::normalize("arithmetic overflow on add", 8, true), "arithmetic overflow on integer +");
  EXPECT_EQ(EsbmcProver::normalize("NaN on ieee_mul", 8), "NaN on multiplication");
  EXPECT_EQ(EsbmcProver::normalize("dereference failure: NULL pointer", 8), "dereference failure: pointer NULL");
  EXPECT_EQ(EsbmcProver::normalize("unwinding assertion loop 3", 8),
            "loop proof reached the unrolling limit of 8 steps (raise --unwind)");
  EXPECT_EQ(EsbmcProver::normalize("division by zero", 8), "division by zero");
  EXPECT_EQ(EsbmcProver::normalize("arithmetic overflow on shl", 8), "shift distance, operand or result out of range");
  EXPECT_EQ(EsbmcProver::normalize("precondition of 'half'", 8), "precondition of 'half'");
}

TEST(EsbmcProver, KnownSolvers) {
  EXPECT_TRUE(EsbmcProver::knownSolver("bitwuzla"));
  EXPECT_TRUE(EsbmcProver::knownSolver("z3"));
  EXPECT_FALSE(EsbmcProver::knownSolver("minisat"));
  EXPECT_FALSE(EsbmcProver::knownSolver("cadical"));
}

TEST(EsbmcProver, SolverIsPartOfTheConfiguration) {
  EsbmcProver::Options a, b;
  b.solver = "z3";
  EXPECT_NE(EsbmcProver(a).configuration(), EsbmcProver(b).configuration());
}

// SLV-99.
TEST(EsbmcProver, MemoryLimitIsNotPartOfTheConfiguration) {
  EsbmcProver::Options a, b;
  b.memoryLimitMB = 16384;
  EXPECT_EQ(EsbmcProver(a).configuration(), EsbmcProver(b).configuration());
  EXPECT_EQ(EsbmcProver(b).memoryLimitMB(), 16384u);
}

TEST(EsbmcProver, TimeoutIsNotPartOfTheConfiguration) {
  EsbmcProver::Options a, b;
  b.timeoutSeconds = 600;
  EXPECT_EQ(EsbmcProver(a).configuration(), EsbmcProver(b).configuration());
  EXPECT_EQ(EsbmcProver(b).timeoutSeconds(), 600u);
}

// PR4 (granskning 2026-12-04): en oavgjord pork-markör är inget svar, också
// när en annan egenskap är FAILED.
TEST(EsbmcProver, UndecidedMarkerBesideAFailureIsAnError) {
  auto r = EsbmcProver::parseOutput(
      "** Results:\nf.c, function g\n  FAILED       [g.assertion.1]  line 3  pork: reached g 1\n"
      "  UNKNOWN      [g.assertion.2]  line 4  pork: reached g 2\n\nVERIFICATION FAILED\n",
      1, kUnwind, kMemory);
  ASSERT_FALSE(r.has_value());
  EXPECT_NE(r.error().message.find("could not decide 'pork: reached g 2'"), std::string::npos);
}

// SLV-81: a proof program with a loop from the source (a pork_ln counter)
// is first proved with PORK_CAP + 1 rounds, as with cbmc. The script stands
// in for esbmc and records unwind bounds or floating-point encodings.
namespace {

std::string loopProgram(unsigned most, const char* body) {
  return "#define PORK_CAP 4ul\nunsigned __VERIFIER_nondet_unsigned(void);\nint __VERIFIER_nondet_int(void);\n"
         "void pork_harness(void) {\n  unsigned n = __VERIFIER_nondet_unsigned();\n  __CPROVER_assume(n <= " +
         std::to_string(most) +
         "u);\n  int x = __VERIFIER_nondet_int();\n  unsigned long pork_ln1 = 0;\n  for (unsigned i = 0; i < n; ++i) {\n"
         "    __CPROVER_assert(pork_ln1 < 63ul, \"loop proof reached the unrolling limit of 64 steps (raise --unwind)\");\n"
         "    pork_ln1 = pork_ln1 + 1;\n    " +
         body + "\n  }\n}\n";
}

struct ProverLog {
  llvm::SmallString<128> log, script;
  explicit ProverLog(bool logEncoding = false) {
    int fd = -1;
    if (llvm::sys::fs::createTemporaryFile("pork-unwind", "log", fd, log)) return;
    llvm::raw_fd_ostream(fd, true).close();
    if (llvm::sys::fs::createTemporaryFile("pork-fake-esbmc", "sh", fd, script)) return;
    llvm::raw_fd_ostream os(fd, true);
    os << "#!/bin/sh\nif [ \"$1\" = --version ]; then exec esbmc --version; fi\n";
    if (logEncoding)
      os << "case \" $* \" in *' --fp2bv '*) echo bits;; *) echo native;; esac >> '" << log.str() << "'\n";
    else
      os << "prev=\nfor a in \"$@\"; do [ \"$prev\" = --unwind ] && echo \"$a\" >> '" << log.str()
         << "'; prev=$a; done\n";
    os << "exec esbmc \"$@\"\n";
    os.close();
    llvm::sys::fs::setPermissions(script, llvm::sys::fs::owner_all);
  }
  ~ProverLog() {
    llvm::sys::fs::remove(log);
    llvm::sys::fs::remove(script);
  }
  std::string contents() const {
    auto b = llvm::MemoryBuffer::getFile(log);
    return b ? (*b)->getBuffer().str() : std::string();
  }
};

bool haveEsbmc() { return static_cast<bool>(llvm::sys::findProgramByName("esbmc")); }

EsbmcProver::Options options(const ProverLog& u) {
  EsbmcProver::Options o;
  o.esbmc = u.script.str().str();
  return o;
}

}  // namespace

TEST(EsbmcProverShortPass, LoopWithinTheModelIsProvedInTheShortPass) {
  if (!haveEsbmc()) GTEST_SKIP() << "no esbmc";
  ProverLog u;
  auto r = EsbmcProver(options(u)).prove(loopProgram(4, "(void)x;"));
  ASSERT_TRUE(r.has_value()) << r.error().message;
  EXPECT_TRUE(r->empty());
  EXPECT_EQ(u.contents(), "5\n");
}

TEST(EsbmcProverShortPass, LoopThatNeedsMoreRoundsGetsTheFullRun) {
  if (!haveEsbmc()) GTEST_SKIP() << "no esbmc";
  ProverLog u;
  auto r = EsbmcProver(options(u)).prove(loopProgram(10, "(void)x;"));
  ASSERT_TRUE(r.has_value()) << r.error().message;
  EXPECT_TRUE(r->empty()) << (*r)[0].description;
  EXPECT_EQ(u.contents(), "5\n64\n");
}

TEST(EsbmcProverShortPass, FindingIsReportedByTheFullRun) {
  if (!haveEsbmc()) GTEST_SKIP() << "no esbmc";
  ProverLog u;
  auto r = EsbmcProver(options(u)).prove(loopProgram(4, "(void)(x + 1);"));
  ASSERT_TRUE(r.has_value()) << r.error().message;
  EXPECT_EQ(r->size(), 1u);
  EXPECT_EQ(u.contents(), "5\n64\n64\n");
}

TEST(EsbmcProver, FloatRepresentationUsesBitVectors) {
  if (!haveEsbmc()) GTEST_SKIP() << "no esbmc";
  ProverLog log(true);
  EsbmcProver prover(options(log));
  EXPECT_NE(prover.configuration().find("--fp2bv"), std::string::npos);
  for (const char* decl : {"double x;", "void *memcpy(void *, const void *, unsigned long);",
                           "double x; void *memcpy(void *, const void *, unsigned long);",
                           "_Bool std__signbit__float(float);", "double std__copysign__double__double(double, double);"}) {
    auto result = prover.prove(std::string(decl) + "\nvoid pork_harness(void) { __CPROVER_assert(1, \"ok\"); }\n");
    ASSERT_TRUE(result.has_value()) << result.error().message;
    EXPECT_TRUE(result->empty());
  }
  EXPECT_EQ(log.contents(), "native\nnative\nbits\nbits\nbits\n");
}

// When the run that lists every finding times out, the single counterexample
// of the first run is left. If it is only where the model ends, one more run
// with the model's limits assumed looks for an error of the program.
namespace {

struct SlowListing {
  llvm::SmallString<128> script;
  SlowListing() {
    int fd = -1;
    if (llvm::sys::fs::createTemporaryFile("pork-fake-esbmc", "sh", fd, script)) return;
    llvm::raw_fd_ostream os(fd, true);
    os << "#!/bin/sh\nif [ \"$1\" = --version ]; then exec esbmc --version; fi\n"
          "case \" $* \" in *' --multi-property '*) exec sleep 30;; esac\nexec esbmc \"$@\"\n";
    os.close();
    llvm::sys::fs::setPermissions(script, llvm::sys::fs::owner_all);
  }
  ~SlowListing() { llvm::sys::fs::remove(script); }
  EsbmcProver::Options options() const {
    EsbmcProver::Options o;
    o.esbmc = script.str().str();
    o.timeoutSeconds = 2;
    return o;
  }
};

std::string limitProgram(const char* check) {
  return std::string("#ifndef PORK_LIMIT\n#define PORK_LIMIT(c, m) (__CPROVER_assert((c), (m)), __CPROVER_assume(c))\n"
                     "#endif\nint __VERIFIER_nondet_int(void);\nvoid pork_harness(void) {\n"
                     "  int n = __VERIFIER_nondet_int();\n"
                     "  PORK_LIMIT(n <= 4, \"std::vector may grow beyond 4 elements (raise --vector-growth)\");\n  ") +
         check + "\n}\n";
}

}  // namespace

TEST(EsbmcProverSlowListing, AnErrorComesBeforeTheModelLimit) {
  if (!haveEsbmc()) GTEST_SKIP() << "no esbmc";
  SlowListing s;
  auto r = EsbmcProver(s.options()).prove(limitProgram("__CPROVER_assert(n != 3, \"precondition of 'f': n != 3\");"));
  ASSERT_TRUE(r.has_value()) << r.error().message;
  ASSERT_FALSE(r->empty());
  EXPECT_EQ((*r)[0].description, "precondition of 'f': n != 3");
}

TEST(EsbmcProverSlowListing, AModelLimitAloneStays) {
  if (!haveEsbmc()) GTEST_SKIP() << "no esbmc";
  SlowListing s;
  auto r = EsbmcProver(s.options()).prove(limitProgram("__CPROVER_assert(n <= 4, \"precondition of 'f': n <= 4\");"));
  ASSERT_TRUE(r.has_value()) << r.error().message;
  ASSERT_EQ(r->size(), 1u);
  EXPECT_EQ((*r)[0].description, "std::vector may grow beyond 4 elements (raise --vector-growth)");
}
