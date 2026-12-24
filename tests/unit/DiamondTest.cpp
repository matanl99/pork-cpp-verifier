#include "Diamond.hpp"

#include <gtest/gtest.h>

namespace {
using namespace pork;

class Script : public IProver {
 public:
  std::string configuration() const override { return "test"; }
  unsigned calls = 0, timeout = 0;
  bool empty = false;
  ProofResult prove(const std::string& program) override {
    if (++calls == timeout) return std::unexpected(ProverError{"timeout", true});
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

TEST(Diamond, TimeoutStopsEachStage) {
  for (unsigned stage : {1, 2, 3}) {
    Fixture f;
    f.prover.timeout = stage;
    auto& v = f.run();
    EXPECT_EQ(v.kind, Verdict::Kind::stone);
    ASSERT_TRUE(v.diamond);
    EXPECT_EQ(v.diamond->status, "timeout");
    EXPECT_EQ(f.prover.calls, stage);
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
  i.arrayAccesses.insert("helper");
  f.facts["i"].callees["helper"].inProject = true;
  EXPECT_EQ(f.run().diamond->detail, "missing executable body for helper");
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
