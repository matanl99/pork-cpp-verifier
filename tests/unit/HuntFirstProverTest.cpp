// Sökpasset före Eva och beviset (HuntFirstProver): vad som blir svaret, vilka
// program som får passet, och att konfigurationen (cachens nyckel) är resten.
#include "HuntFirstProver.hpp"
#include "GpuHuntProver.hpp"
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/raw_ostream.h>
#include "Prepass.hpp"

#include <gtest/gtest.h>

#include <atomic>

namespace {

using pork::HuntFirstProver;
using pork::ProofFailure;
using pork::ProofResult;
using pork::ProverError;

class Fake : public pork::IProver {
 public:
  explicit Fake(ProofResult a, std::string c = "fake", std::string n = "") : answer(std::move(a)), config(std::move(c)), note(std::move(n)) {}
  ProofResult answer;
  std::string config, note;
  std::atomic<int> calls = 0;
  std::string last;
  ProofResult prove(const std::string& program) override {
    last = program;
    ++calls;
    return answer;
  }
  std::string configuration() const override { return config; }
  unsigned timeoutSeconds() const override { return 10; }
  std::string noteFor(const std::string&) const override { return note; }
};

const ProofResult kProved = std::vector<ProofFailure>{};
const ProofResult kFinding = std::vector<ProofFailure>{ProofFailure{"division by zero", "a.cpp", 3, ""}};
const ProofResult kLoopBound =
    std::vector<ProofFailure>{ProofFailure{pork::loopBoundFailure(4), "a.cpp", 5, ""}};
const ProofResult kGrowth = std::vector<ProofFailure>{
    ProofFailure{"std::vector may grow beyond 24 elements (raise --vector-growth)", "a.cpp", 7, ""}};
const ProofResult kTimeout = std::unexpected(ProverError{"cbmc timed out after 3 s", true});
const std::string kProgram = "void pork_harness(void) {}\n";

TEST(HuntFirstProver, AFindingIsTheAnswerAndTheRestDoesNotRun) {
  Fake hunt(kFinding), rest(kProved);
  HuntFirstProver p(hunt, rest);
  EXPECT_EQ(p.prove(kProgram), kFinding);
  EXPECT_EQ(rest.calls, 0);
  EXPECT_EQ(p.programs(), 1u);
  EXPECT_EQ(p.found(), 1u);
}

TEST(HuntFirstProver, NoFindingOrNoAnswerLeavesItToTheRest) {
  for (const ProofResult& h : {kProved, kTimeout, kLoopBound}) {
    Fake hunt(h), rest(kFinding);
    HuntFirstProver p(hunt, rest);
    EXPECT_EQ(p.prove(kProgram), kFinding);
    EXPECT_EQ(rest.calls, 1);
    EXPECT_EQ(p.found(), 0u);
  }
}

TEST(HuntFirstProver, LoopBoundsAreDroppedFromAFinding) {
  ProofResult both = std::vector<ProofFailure>{kLoopBound->front(), kFinding->front()};
  Fake hunt(both), rest(kProved);
  HuntFirstProver p(hunt, rest);
  EXPECT_EQ(p.prove(kProgram), kFinding);
}

// A call without a contract (SLV-21) is an answer: the proof would only
// give the same, and the finding of the pass may come from its any result.
TEST(HuntFirstProver, AMissingContractIsKeptInTheAnswer) {
  ProofResult both = std::vector<ProofFailure>{kFinding->front(), ProofFailure{"no body", "", 0, "f__int"}};
  Fake hunt(both), rest(kProved);
  HuntFirstProver p(hunt, rest);
  EXPECT_EQ(p.prove(kProgram), both);
  EXPECT_EQ(rest.calls, 0);
}

// The pass cuts executions off at a few rounds: past a finding of the model
// (a container that may grow beyond it) an error may be left out, so such
// a finding is no answer and the proof runs.
TEST(HuntFirstProver, AFindingOfTheModelIsNoAnswer) {
  Fake hunt(kGrowth), rest(kFinding);
  HuntFirstProver p(hunt, rest);
  EXPECT_EQ(p.prove(kProgram), kFinding);
  EXPECT_EQ(rest.calls, 1);
  EXPECT_EQ(p.found(), 0u);
}

TEST(HuntFirstProver, OnlyProofProgramsAreHunted) {
  // Nåbarhet, förvillkorens självtest och beroendeoraklet: en FAILURE
  // där är ett svar, inte ett fel.
  for (std::string program : {"#define PORK_REACH_f\n" + kProgram,
                              kProgram + "__CPROVER_assert(0, \"" + pork::kSatisfiableMarker + "\");\n",
                              kProgram + "__CPROVER_assert(x, \"" + pork::kOracleMarker + "\");\n"}) {
    Fake hunt(kFinding), rest(kProved);
    HuntFirstProver p(hunt, rest);
    EXPECT_EQ(p.prove(program), kProved);
    EXPECT_EQ(hunt.calls, 0);
    EXPECT_EQ(p.programs(), 0u);
  }
}

TEST(HuntFirstProver, ConfigurationAndLimitsAreTheRests) {
  Fake hunt(kProved, "hunt config"), rest(kProved, "rest config");
  HuntFirstProver p(hunt, rest);
  EXPECT_EQ(p.configuration(), "rest config");
  EXPECT_EQ(p.timeoutSeconds(), 10u);
}

TEST(HuntFirstProver, TheNoteComesFromWhicheverAnswered) {
  Fake hunt(kFinding, "h", "cadical crashed (SIGABRT), checked with minisat"), rest(kProved, "r", "rest note");
  HuntFirstProver p(hunt, rest);
  (void)p.prove(kProgram);
  EXPECT_EQ(p.noteFor(kProgram), "cadical crashed (SIGABRT), checked with minisat");
  hunt.answer = kProved;
  (void)p.prove(kProgram);
  EXPECT_EQ(p.noteFor(kProgram), "rest note");
}

}  // namespace


namespace {
const std::string floating = "void foo(void){}\nvoid pork_harness(void)\n{\n"
    "  double pork_a0 = __VERIFIER_nondet_pork_double();\n  f__entry(pork_a0);\n}\n";

TEST(Prepass, OnlyTheOriginalAnswerEscapes) {
  Fake probe(kFinding), rest(kTimeout);
  pork::Prepass p("samples", &probe, rest);
  EXPECT_EQ(p.prove(floating), kTimeout);
  rest.answer = kProved;
  EXPECT_EQ(p.prove(floating), kProved);
  rest.answer = kFinding;
  EXPECT_EQ(p.prove(floating), kFinding);
  probe.answer = kTimeout;
  EXPECT_EQ(p.prove(floating), kFinding);
  probe.answer = kFinding;
  probe.answer->front().line++;
  EXPECT_EQ(p.prove(floating), kFinding);
  EXPECT_EQ(p.confirmed.load(), 1u);
  EXPECT_EQ(p.forwarded.load(), 4u);
  EXPECT_EQ(rest.calls, 5);
  EXPECT_NE(p.configuration(), rest.configuration());
}

TEST(Prepass, SkipWitnessesAndOtherDomains) {
  Fake probe(kFinding), rest(kProved);
  pork::Prepass p("quick", &probe, rest);
  // Neither is probed: both answers are the rest's.
  EXPECT_EQ(p.prove("#define PORK_REACH_f 1\n" + floating), kProved);
  EXPECT_EQ(p.prove(kProgram), kProved);
  EXPECT_EQ(p.probes.load(), 0u);
  EXPECT_EQ(p.forwarded.load(), 1u);
  EXPECT_EQ(rest.calls, 2);
}
}

namespace {
TEST(Prepass, SizeLiteralOnEitherSideAndNoTypeDigits) {
  for (std::string guard : {"(((unsigned long)11) == (s).size)", "((s).size == ((unsigned long)11))",
                            "(((unsigned long)11) >= (*s).size)", "((*s).size <= 11ul)"}) {
    Fake probe(kProved), rest(kProved);
    pork::Prepass p("samples", &probe, rest);
    auto input = "int f__entry(void) { return (" + guard + " && basic_string_view_char__5742f0a7); }\n"
        "void pork_harness(void)\n{\n"
        "  struct v_std__basic_string_char__id pork_a0 = __VERIFIER_nondet_s();\n"
        "  __CPROVER_assume(pork_a0.size <= PORK_BOUND);\n  f__entry(pork_a0);\n}\n";
    EXPECT_EQ(p.prove(input), kProved) << guard;
    for (int n : {10, 11, 12})
      EXPECT_TRUE(probe.last.contains("pork_a0.size == " + std::to_string(n) + "ul")) << guard;
    EXPECT_FALSE(probe.last.contains("pork_a0.size == 5742ul"));
  }
}
}

TEST(Prepass, SamplesKeepPrecisionAndTheOriginalBody) {
  Fake probe(kProved), rest(kProved);
  pork::Prepass p("samples", &probe, rest);
  auto program = "double f__entry(double x) { return x - 0.25; }\n" + floating;
  EXPECT_EQ(p.prove(program), kProved);
  EXPECT_EQ(rest.last, program);
  EXPECT_TRUE(probe.last.contains("return x - 0.25;"));
  EXPECT_TRUE(probe.last.contains("pork_a0 == 0x1p-2"));
  EXPECT_TRUE(probe.last.contains("pork_a0 == 0x1.0000000000001p-2"));
  EXPECT_TRUE(probe.last.contains("pork_a0 == 0x1.999999999999ap-4"));
  EXPECT_TRUE(probe.last.contains("pork_a0 == 0x0p+0"));
}

TEST(Prepass, CharacterClassesKeepEdgesAndArithmeticConstants) {
  Fake probe(kProved), rest(kProved);
  pork::Prepass p("samples", &probe, rest);
  std::string input =
      "int f__entry(void) { return c >= ((int)48) && c <= ((int)57) && c - ((int)53) && c != -87; }\n"
      "void pork_harness(void)\n{\n"
      "  struct v_std__basic_string_char__id pork_a0 = __VERIFIER_nondet_s();\n"
      "  __CPROVER_assume(pork_a0.size <= PORK_BOUND);\n  f__entry(pork_a0);\n}\n";
  EXPECT_EQ(p.prove(input), kProved);
  EXPECT_EQ(rest.last, input);
  for (int n : {47, 48, 49, 52, 53, 54, 56, 57, 58, 169})
    EXPECT_TRUE(probe.last.contains("data[0ul] == " + std::to_string(n) + " ")) << n;
}

namespace {
const std::string gpuProgram =
    "int f__entry(int x) { return 100 / x; }\nvoid pork_harness(void)\n{\n"
    "  int pork_a0 = __VERIFIER_nondet_pork_int();\n  f__entry(pork_a0);\n}\n";

TEST(GpuHunt, RestrictsOnlyOriginalInputs) {
  using pork::GpuHuntProver;
  const auto replay = GpuHuntProver::restrictInputs(gpuProgram, "4294967295\n");
  EXPECT_TRUE(replay.contains("__CPROVER_assume((unsigned int)pork_a0 == 4294967295u);"));
  EXPECT_EQ(std::count(replay.begin(), replay.end(), '\n'), std::count(gpuProgram.begin(), gpuProgram.end(), '\n'));
  for (auto bad : {"", "-1\n", "42;\n", "4294967296\n", "0 1\n", "0\n1\n", "1"})
    EXPECT_TRUE(GpuHuntProver::restrictInputs(gpuProgram, bad).empty());
  auto two = gpuProgram;
  two.insert(two.rfind("pork_a0);") + 7, ", pork_a1");
  EXPECT_TRUE(GpuHuntProver::restrictInputs(two, "2 5\n").contains("pork_a1 == 5u"));
  EXPECT_TRUE(GpuHuntProver::restrictInputs(two, "2\n").empty());
}

TEST(GpuHunt, UnavailableFallsBackWithoutChangingCacheKey) {
  Fake cbmc(kFinding), rest(kProved, "original");
  pork::GpuHuntProver gpu("", cbmc);
  HuntFirstProver first(gpu, rest);
  EXPECT_EQ(first.prove(gpuProgram), kProved);
  EXPECT_EQ(first.configuration(), "original");
  EXPECT_EQ(rest.last, gpuProgram);
  EXPECT_EQ(cbmc.calls, 0);
  EXPECT_EQ(gpu.unavailable.load(), 1u);
}

TEST(GpuHunt, OnlyAConfirmedCounterexampleCanShortCircuit) {
  llvm::SmallString<128> path;
  int fd;
  ASSERT_FALSE(llvm::sys::fs::createTemporaryFile("pork-test-gpu", "sh", fd, path));
  {
    llvm::raw_fd_ostream os(fd, true);
#ifdef __linux__
    os << "#!/bin/sh\nwhile read n; do dd bs=1 count=$n >/dev/null; echo N 0; done\n";
#else
    os << "#!/bin/sh\necho 0\n";
#endif
  }
  ASSERT_FALSE(llvm::sys::fs::setPermissions(path, llvm::sys::fs::owner_all));
  for (const auto& reply : {kProved, kTimeout, kLoopBound, kFinding}) {
    Fake cbmc(reply), rest(kTimeout);
    pork::GpuHuntProver gpu(path.str().str(), cbmc);
    HuntFirstProver first(gpu, rest);
    auto result = first.prove(gpuProgram);
    EXPECT_EQ(cbmc.calls, 1);
    EXPECT_TRUE(cbmc.last.contains("pork_a0 == 0u"));
    if (reply == kFinding) {
      EXPECT_EQ(result, kFinding);
      EXPECT_EQ(rest.calls, 0);
    } else {
      EXPECT_EQ(result, kTimeout);
      EXPECT_EQ(rest.last, gpuProgram);
    }
  }
  {
    Fake cbmc(kFinding, "cbmc", "solver crashed"), rest(kFinding, "normal", "normal retry");
    pork::GpuHuntProver gpu(path.str().str(), cbmc);
    HuntFirstProver first(gpu, rest);
    EXPECT_EQ(first.prove(gpuProgram), kFinding);
    EXPECT_EQ(rest.last, gpuProgram);
    EXPECT_EQ(first.noteFor(gpuProgram), "normal retry");
    cbmc.note.clear();
    EXPECT_EQ(first.prove(gpuProgram), kFinding);
    EXPECT_EQ(rest.calls, 1);
    EXPECT_TRUE(first.noteFor(gpuProgram).empty());
  }
  llvm::sys::fs::remove(path);
}
}  // namespace

#ifdef __linux__
TEST(GpuHunt, SharesWorkerAndDisablesItOnBrokenReply) {
  llvm::SmallString<128> path;
  int fd;
  ASSERT_FALSE(llvm::sys::fs::createTemporaryFile("pork-test-gpu", "sh", fd, path));
  {
    llvm::raw_fd_ostream os(fd, true);
    os << "#!/bin/sh\n"
          "for reply in 'N unsupported' 'N nothing' 'N miss' 'H unsupported' 'H nothing' 'H miss' 'H 0' 'broken'; do\n"
          "  read n || exit 1\n"
          "  dd bs=1 count=$n >/dev/null\n"
          "  echo \"$reply\"\n"
          "done\n";
  }
  ASSERT_FALSE(llvm::sys::fs::setPermissions(path, llvm::sys::fs::owner_all));
  Fake cbmc(kFinding), rest(kProved);
  pork::GpuHuntProver gpu(path.str().str(), cbmc);
  HuntFirstProver first(gpu, rest);
  // An answer after a kernel cache hit is as valid as one without: none
  // of the six disables the search, and the finding after them is found.
  for (int i = 0; i < 6; ++i) EXPECT_EQ(first.prove(gpuProgram), kProved);
  EXPECT_EQ(gpu.unavailable.load(), 0u);
  EXPECT_EQ(first.prove(gpuProgram), kFinding);
  EXPECT_EQ(first.prove(gpuProgram), kProved);
  EXPECT_EQ(first.prove(gpuProgram), kProved);
  EXPECT_EQ(gpu.reused.load(), 4u);
  EXPECT_EQ(gpu.unsupported.load(), 2u);
  EXPECT_EQ(gpu.nothing.load(), 2u);
  EXPECT_EQ(gpu.misses.load(), 2u);
  EXPECT_EQ(gpu.unavailable.load(), 2u);
  EXPECT_EQ(cbmc.calls, 1);
  EXPECT_EQ(rest.calls, 8);
  llvm::sys::fs::remove(path);
}

TEST(GpuHunt, ExitedWorkerFallsBack) {
  Fake cbmc(kFinding), rest(kProved);
  pork::GpuHuntProver gpu("/bin/false", cbmc);
  HuntFirstProver first(gpu, rest);
  EXPECT_EQ(first.prove(gpuProgram), kProved);
  EXPECT_EQ(gpu.unavailable.load(), 1u);
  EXPECT_EQ(cbmc.calls, 0);
}
#endif

TEST(GpuHunt, ReplaysFiniteFloatingBitsWithoutDecimalRounding) {
  using pork::GpuHuntProver;
  const std::string program =
      "\nvoid pork_harness(void)\n{\n"
      "  double pork_a0 = __VERIFIER_nondet_pork_double();\n"
      "  double pork_a1 = __VERIFIER_nondet_pork_double();\n"
      "  f__entry(pork_a0, pork_a1);\n}\n";
  auto replay = GpuHuntProver::restrictInputs(program, "9223372036854775808 1\n");
  EXPECT_TRUE(replay.contains("pork_bits0.u == 9223372036854775808ULL"));
  EXPECT_TRUE(replay.contains("pork_bits1.u == 1ULL"));
  EXPECT_FALSE(GpuHuntProver::restrictInputs(program, "18442240474082181119 18442240474082181119\n").empty());
  for (auto bad : {"9218868437227405312 0\n", "0 9221120237041090560\n", "18446744073709551616 0\n"})
    EXPECT_TRUE(GpuHuntProver::restrictInputs(program, bad).empty());
  const std::string single =
      "\nvoid pork_harness(void)\n{\n"
      "  float pork_a0 = __VERIFIER_nondet_pork_float();\n"
      "  f__entry(pork_a0);\n}\n";
  EXPECT_TRUE(GpuHuntProver::restrictInputs(single, "2147483648\n").contains("2147483648ULL"));
  EXPECT_TRUE(GpuHuntProver::restrictInputs(single, "2139095040\n").empty());
  EXPECT_TRUE(GpuHuntProver::restrictInputs(single, "4294967296\n").empty());
}

TEST(GpuHunt, AFreeValueThatIsAssignedIsNoInput) {
  using pork::GpuHuntProver;
  const std::string program =
      "\nvoid pork_harness(void)\n{\n"
      "  struct P pork_a0 = __VERIFIER_nondet_pork_struct_P();\n"
      "  struct C pork_r1 = __VERIFIER_nondet_pork_struct_C();\n"
      "  pork_a0.game = &pork_r1;\n"
      "  pork_a0.size = __VERIFIER_nondet_pork_unsigned_long();\n"
      "  f__entry(pork_a0);\n}\n";
  auto replay = GpuHuntProver::restrictInputs(program, "|{1,2}|{3}\n");
  EXPECT_TRUE(replay.contains("struct P pork_a0 = {1,2};"));
  EXPECT_TRUE(replay.contains("struct C pork_r1 = {3};"));
  EXPECT_TRUE(replay.contains("  pork_a0.size = __VERIFIER_nondet_pork_unsigned_long();\n"));
  // One part of the reply for each declared input, no more and no fewer.
  EXPECT_TRUE(GpuHuntProver::restrictInputs(program, "|{1,2}\n").empty());
  EXPECT_TRUE(GpuHuntProver::restrictInputs(program, "|{1,2}|{3}|4\n").empty());
  const std::string other =
      "\nvoid pork_harness(void)\n{\n"
      "  int local = __VERIFIER_nondet_pork_int();\n"
      "  f__entry(local);\n}\n";
  EXPECT_TRUE(GpuHuntProver::restrictInputs(other, "|1\n").empty());
}

TEST(GpuHunt, LibraryHasNoLineThatNamesAFile) {
  llvm::SmallString<128> dir;
  ASSERT_FALSE(llvm::sys::fs::createUniqueDirectory("pork-test-lib", dir));
  auto write = [&](const char* name, const char* text) {
    std::error_code ec;
    llvm::raw_fd_ostream os((dir + "/" + name).str(), ec);
    os << text;
    return (dir + "/" + name).str();
  };
  write("pork_contracts.h", "#pragma once\n#define PORK_TWO 2\n");
  auto file = write("own.c", "#include \"pork_contracts.h\"\n%:include <x.h>\n?\?=include <y.h>\nint twice(int x) { return x * PORK_TWO; }\n");
  auto text = pork::GpuHuntProver::library({file}, {dir.str().str()});
  EXPECT_TRUE(text.starts_with("\n/* pork contract library */\n"));
  EXPECT_TRUE(text.contains("#define PORK_TWO 2\n"));
  EXPECT_TRUE(text.contains("int twice(int x) { return x * PORK_TWO; }\n"));
  EXPECT_LT(text.find("PORK_TWO 2"), text.find("int twice"));
  for (auto gone : {"include", "pragma", "%:", "?\?="}) EXPECT_FALSE(text.contains(gone)) << gone;
  llvm::sys::fs::remove((dir + "/pork_contracts.h").str());
  llvm::sys::fs::remove(file);
  llvm::sys::fs::remove(dir);
}

TEST(GpuHunt, StructuredReplayOnlyReplacesInputInitializers) {
  const std::string input =
      "struct S { unsigned size; int data[2]; };\nvoid pork_harness(void)\n{\n"
      "  struct S self = __VERIFIER_nondet_pork_struct_S();\n"
      "  int pork_a0 = __VERIFIER_nondet_pork_int();\n"
      "  __CPROVER_assume(self.size <= 2);\n  f__entry(&self, pork_a0);\n}\n";
  auto replay = pork::GpuHuntProver::restrictInputs(input, "|{2,{-1,0}}|7\n");
  EXPECT_TRUE(replay.contains("struct S self = {2,{-1,0}};"));
  EXPECT_TRUE(replay.contains("int pork_a0 = 7;"));
  EXPECT_TRUE(replay.ends_with("__CPROVER_assume(self.size <= 2);\n  f__entry(&self, pork_a0);\n}\n"));
  // A union member is named by position and written as a<position>.
  const std::string tagged =
      "struct V { unsigned long index; union { int a0; struct { int x; int y; } a1; } u; };\nvoid pork_harness(void)\n{\n"
      "  struct V pork_a0 = __VERIFIER_nondet_pork_struct_V();\n  f__entry(&pork_a0);\n}\n";
  EXPECT_TRUE(pork::GpuHuntProver::restrictInputs(tagged, "|{1,{.1={3,-4}}}\n")
                  .contains("struct V pork_a0 = {1,{.a1={3,-4}}};"));
  for (auto bad : {"|{1,{.x={3,-4}}}\n", "|{1,{.1{3,-4}}}\n", "|{1,{.64=3}}\n", "|{1,{.-1=3}}\n", "|{1,{3,.1=4}}\n",
                   "|{1,{.1=}}\n", "|.1=3\n"})
    EXPECT_TRUE(pork::GpuHuntProver::restrictInputs(tagged, bad).empty()) << bad;
  // The smallest 64-bit value is written without a literal of its own.
  auto lowest = pork::GpuHuntProver::restrictInputs(input, "|{2,{-1,0}}|-9223372036854775808\n");
  EXPECT_TRUE(lowest.contains("int pork_a0 = (-9223372036854775807-1);"));
  // Only the receiver, pork_a<n>, pork_a<n>__<part> and pork_r<n> are inputs.
  for (auto name : {"pork_argv", "pork_a", "pork_a0x", "pork_ax0"}) {
    auto other = input;
    for (auto at = other.find("pork_a0"); at != other.npos; at = other.find("pork_a0", at + 1))
      other.replace(at, 7, name);
    EXPECT_TRUE(pork::GpuHuntProver::restrictInputs(other, "|{2,{-1,0}}|7\n").empty()) << name;
  }
  for (auto bad : {"|{2,{0,0}}\n", "|{}|1\n", "|{1,}|1\n", "|{0}|1|2\n",
                   "|{1}|1;\n", "|{0}|1\n2\n", "|{0}|9223372036854775808\n"})
    EXPECT_TRUE(pork::GpuHuntProver::restrictInputs(input, bad).empty());
}
