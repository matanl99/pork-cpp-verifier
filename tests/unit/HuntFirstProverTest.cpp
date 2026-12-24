// Sökpasset före Eva och beviset (HuntFirstProver): vad som blir svaret, vilka
// program som får passet, och att konfigurationen (cachens nyckel) är resten.
#include "HuntFirstProver.hpp"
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
  p.prove("#define PORK_REACH_f 1\n" + floating);
  p.prove(kProgram);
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
    p.prove(input);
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
  p.prove(program);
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
  p.prove(input);
  EXPECT_EQ(rest.last, input);
  for (int n : {47, 48, 49, 52, 53, 54, 56, 57, 58, 169})
    EXPECT_TRUE(probe.last.contains("data[0ul] == " + std::to_string(n) + " ")) << n;
}
