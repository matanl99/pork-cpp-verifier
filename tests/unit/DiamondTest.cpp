#include "Diamond.hpp"
#include "Reasons.hpp"

#include <gtest/gtest.h>

namespace {
using namespace pork;

class Script : public IProver {
 public:
  std::string configuration() const override { return "test"; }
  unsigned calls = 0, timeout = 0, crash = 0;
  bool empty = false, retryTimeout = false;
  std::vector<std::string> programs{};
  // A counterexample for the equality question, when set.
  std::string differ{};
  ProofResult prove(const std::string& program) override {
    ++calls;
    programs.push_back(program);
    if (!differ.empty() && program.contains("different observable results"))
      return std::vector<ProofFailure>{{"different observable results", "", 0, "", differ}};
    if (calls == crash) return std::unexpected(ProverError{"cbmc exited with status 6", false});
    if (calls == timeout || (retryTimeout && calls == 5)) return std::unexpected(ProverError{"timeout", true});
    if (program.contains(kGoldMarker) && !empty)
      return std::vector<ProofFailure>{{kGoldMarker, "", 0, ""}};
    return std::vector<ProofFailure>{};
  }
};

struct Fixture {
  FactsMap facts;
  Evidence evidence;
  Script prover;
  Fixture() {
    for (const std::string id : {"i", "r"}) {
      auto& f = facts[id];
      f.usr = f.name = id;
      f.c = CFunction{};
      (**f.c).name = id;
      (**f.c).comparison.alternative = true;
      (**f.c).comparison.observations = " && pork_ra == pork_rb";
      evidence[id].kind = Verdict::Kind::silver;
    }
    facts["i"].replacement = Replacement{"r", "r", "", "", ""};
  }
  Verdict& run() {
    diamond(facts, evidence, prover, 1);
    return evidence.at("i");
  }
};

TEST(Diamond, RestrictedEqualityTimeoutKeepsTheAttemptSeparateFromEvidence) {
  Fixture f;
  (**f.facts["i"].c).proofDomain = "x <= 8";
  f.prover.timeout = 3;
  f.prover.retryTimeout = true;
  auto& v = f.run();
  EXPECT_EQ(f.prover.calls, 5u);
  EXPECT_TRUE(v.limitHit);
  EXPECT_TRUE(v.reason.contains("within PORK_PROVED_FOR(x <= 8)")) << v.reason;
  EXPECT_TRUE(v.provedFor.empty());
}

TEST(Diamond, TimeoutStopsEachStage) {
  for (unsigned stage : {1, 2, 3}) {
    Fixture f;
    f.prover.timeout = stage;
    auto& v = f.run();
    EXPECT_EQ(v.kind, Verdict::Kind::stone);
    ASSERT_TRUE(v.diamond);
    EXPECT_EQ(v.diamond->status, "timeout");
    EXPECT_EQ(f.prover.calls, stage);
    EXPECT_TRUE(v.limitHit) << stage;
  }
}

// The limit line follows the verdict: a timeout in any stage is a time
// limit, and only a prover that failed otherwise is a tool error.
TEST(Diamond, LimitLineNamesTimeoutNotToolError) {
  for (unsigned stage : {1, 2, 3}) {
    Fixture f;
    f.prover.timeout = stage;
    auto& v = f.run();
    auto limit = limitOf(v.reason, "i", "cbmc", v.sizeBound, v.limitHit);
    ASSERT_TRUE(limit) << v.reason;
    EXPECT_EQ(limit->kind, "time") << stage << ": " << limitText(*limit);
  }
  for (unsigned stage : {1, 2, 3}) {
    Fixture f;
    f.prover.crash = stage;
    auto& v = f.run();
    EXPECT_FALSE(v.limitHit) << stage;
    auto limit = limitOf(v.reason, "i", "cbmc", v.sizeBound, v.limitHit);
    ASSERT_TRUE(limit) << v.reason;
    EXPECT_EQ(limit->kind, "tool error") << stage;
  }
}

// SLV-192: only the equality question runs the two bodies, so only its
// timeout names their products.
TEST(Diamond, TimeoutNamesProductsOnlyInTheEqualityQuestion) {
  for (unsigned stage : {1, 2, 3}) {
    Fixture f;
    (**f.facts["i"].c).openProducts = {"the product at line 9"};
    f.facts["r"].file = "reference.cpp";
    (**f.facts["r"].c).openProducts = {"the product at line 4"};
    f.prover.timeout = stage;
    auto& v = f.run();
    ASSERT_TRUE(v.diamond);
    EXPECT_EQ(v.diamond->status, "timeout");
    const bool named = v.reason.find("multiply two values that the inputs choose") != std::string::npos;
    EXPECT_EQ(named, stage == 3) << v.reason;
    if (stage == 3) {
      EXPECT_NE(v.reason.find("the product at line 9 and the product at reference.cpp:4 (in r) multiply"), std::string::npos)
          << v.reason;
      EXPECT_EQ(v.diamond->domain, "covered");
    }
  }
}

TEST(Diamond, EmptyDomainCannotProveEquality) {
  Fixture f;
  f.prover.empty = true;
  auto& v = f.run();
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_EQ(v.diamond->domain, "empty");
  EXPECT_EQ(f.prover.calls, 1u);
}

TEST(Diamond, ReferenceBoundCapsResultAtGold) {
  Fixture f;
  f.evidence["r"].sizeBound = 12;
  auto& v = f.run();
  EXPECT_EQ(v.kind, Verdict::Kind::silver);
  EXPECT_EQ(v.gold.status, GoldResult::Status::proved);
  EXPECT_FALSE(v.diamond->proved);
}

TEST(Diamond, BufferCoverageOnlyDischargesTheSpanInputBound) {
  for (int limit = 0; limit <= 4; ++limit) {
    Fixture f;
    auto& i = **f.facts["i"].c;
    auto& r = **f.facts["r"].c;
    f.facts["i"].replacement->bufferReferenceSignature = "pointer";
    r.comparison.signature = "pointer";
    r.comparison.buffer = Comparison::Buffer::pointer;
    i.comparison.buffer = Comparison::Buffer::span;
    i.bounded = i.harnessBounded = i.vectorB = true;
    if (limit == 1) i.bodyBounded = true;
    if (limit == 2) i.boundedB = true;
    if (limit == 3) f.evidence["i"].sizeBound = 8;
    if (limit == 4) r.harnessBounded = true;
    EXPECT_EQ(f.run().diamond->proved, limit == 0) << limit;
  }
}

TEST(Diamond, MatchingSpansKeepReferenceAndBodyBounds) {
  for (int limit = 0; limit <= 4; ++limit) {
    Fixture f;
    auto& i = **f.facts["i"].c;
    auto& r = **f.facts["r"].c;
    i.comparison.buffer = r.comparison.buffer = Comparison::Buffer::span;
    i.comparison.sharedInputs = r.comparison.sharedInputs = "input";
    i.comparison.spanBound = 4;
    if (limit == 1) r.comparison.spanBound = 4;
    if (limit == 2) r.comparison.spanBound = 0;
    if (limit == 3) i.bodyBounded = true;
    if (limit == 4) r.harnessBounded = true;
    auto& v = f.run();
    EXPECT_EQ(v.diamond->proved, limit == 0) << limit;
    if (limit == 1) EXPECT_EQ(v.sizeBound, 4u);
  }
}

TEST(Diamond, InlinedArrayAccessCannotHideAProjectCall) {
  Fixture f;
  auto& i = (**f.facts["i"].c).comparison;
  auto& r = (**f.facts["r"].c).comparison;
  i.buffer = r.buffer = Comparison::Buffer::fixed;
  i.sharedInputs = r.sharedInputs = "input";
  i.libraryModels.insert("helper");
  f.facts["i"].callees["helper"].inProject = true;
  EXPECT_EQ(f.run().diamond->detail, "missing executable body for helper");
  EXPECT_EQ(f.prover.calls, 0u);
}

// DIA-2: a library call the translation wrote out as its model needs no
// body, also without a shared buffer; one translated as a contract does.
TEST(Diamond, LibraryModelNeedsNoBody) {
  Fixture f;
  (**f.facts["i"].c).comparison.libraryModels.insert("lib");
  f.facts["i"].callees["lib"].inProject = false;
  EXPECT_NE(f.run().diamond->detail, "missing executable body for lib");
  EXPECT_GT(f.prover.calls, 0u);
}

TEST(Diamond, LibraryContractNeedsABody) {
  Fixture f;
  f.facts["i"].callees["lib"].inProject = false;
  EXPECT_EQ(f.run().diamond->detail, "missing executable body for lib");
  EXPECT_EQ(f.prover.calls, 0u);
}

TEST(Diamond, BufferReferenceMustMatchItsDeclaration) {
  Fixture f;
  f.facts["i"].replacement->bufferReferenceSignature = "pointer";
  (**f.facts["i"].c).comparison.buffer = Comparison::Buffer::span;
  (**f.facts["r"].c).comparison.buffer = Comparison::Buffer::pointer;
  EXPECT_EQ(f.run().diamond->detail, "definition signature mismatch");
  EXPECT_EQ(f.prover.calls, 0u);
}

TEST(Diamond, NoMarkerNoQueries) {
  Fixture f;
  f.facts["i"].replacement.reset();
  EXPECT_FALSE(f.run().diamond);
  EXPECT_EQ(f.prover.calls, 0u);
}

TEST(Diamond, IncompatibleTargetsNeverReachProver) {
  Fixture f;
  (**f.facts["i"].c).decls.emplace_back("pork_char_unsigned", "");
  EXPECT_EQ(f.run().kind, Verdict::Kind::stone);
  EXPECT_EQ(f.prover.calls, 0u);
}

TEST(Diamond, RejectConflictingLayouts) {
  Fixture f;
  for (auto& [id, fn] : f.facts) (**fn.c).decls.emplace_back("layout", id);
  EXPECT_EQ(f.run().kind, Verdict::Kind::stone);
  EXPECT_EQ(f.prover.calls, 0u);
}
}  // namespace

// DIA-9: a pair with a declared exit is compared by outcome: both leave
// by the exit (of one exact type) or both return equal observations.
TEST(Diamond, DeclaredExitIsComparedByOutcome) {
  {
    Fixture f;
    for (const std::string id : {"i", "r"}) {
      (**f.facts[id].c).exitType = "std::invalid_argument";
      (**f.facts[id].c).comparison.exitType = "std::invalid_argument";
    }
    auto& v = f.run();
    EXPECT_EQ(v.diamond->status, "equal");
    ASSERT_EQ(f.prover.programs.size(), 3u);
    const auto& equality = f.prover.programs.back();
    EXPECT_TRUE(equality.contains("i__exit(&pork_xa")) << equality;
    EXPECT_TRUE(equality.contains("r__exit(&pork_xb")) << equality;
    EXPECT_TRUE(equality.contains("(pork_xa && pork_xb && 1) || (!pork_xa && !pork_xb && pork_ra == pork_rb)"))
        << equality;
  }
  // Only one side declares it, or the types differ: a throw is never equal.
  for (const std::string other : {"", "std::out_of_range"}) {
    Fixture f;
    (**f.facts["r"].c).exitType = "std::invalid_argument";
    (**f.facts["r"].c).comparison.exitType = "std::invalid_argument";
    (**f.facts["i"].c).exitType = other;
    (**f.facts["i"].c).comparison.exitType = other;
    f.run();
    const auto& equality = f.prover.programs.back();
    EXPECT_TRUE(equality.contains(other.empty() ? " i(" : "i__exit(&pork_xa")) << equality;
    EXPECT_TRUE(equality.contains("(pork_xa && pork_xb && 0)")) << equality;
  }
}

// DIA-9: a difference names the input and both outcomes.
TEST(Diamond, DifferenceNamesBothOutcomes) {
  Fixture f;
  (**f.facts["r"].c).exitType = "std::invalid_argument";
  (**f.facts["r"].c).comparison.exitType = "std::invalid_argument";
  f.prover.differ = "input 0 = -1\nimplementation throws = FALSE\nreference throws = TRUE\n"
                    "implementation = 0\nreference = 0\n";
  auto& v = f.run();
  EXPECT_EQ(v.diamond->status, "different");
  EXPECT_TRUE(v.reason.starts_with(
      "PORK_EQUIVALENT: different observable results: i returns 0, r throws std::invalid_argument\n"))
      << v.reason;
}
