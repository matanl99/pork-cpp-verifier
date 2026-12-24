#include "Shield.hpp"

#include <gtest/gtest.h>
#include <algorithm>

namespace pork::shield {
namespace {
const Function mainFn{"app.o", "build-a", "main"};
const Function ref{"ref.o", "build-b", "compare"};
const Inventory app{"binary", true, {{mainFn, Role::product}}};

TEST(Shield, RequiresIndependentCompleteInventory) {
  EXPECT_TRUE(checkCoverage(app, {mainFn}).complete());
  EXPECT_FALSE(checkCoverage({}, {mainFn}).complete());
  auto inv = app;
  inv.complete = false;
  EXPECT_FALSE(checkCoverage(inv, {mainFn}).complete());
  inv = app;
  inv.artifact.clear();
  EXPECT_FALSE(checkCoverage(inv, {mainFn}).complete());
  EXPECT_FALSE(checkCoverage({"binary", true, {}}, {mainFn}).complete());
}

TEST(Shield, DistinguishesSpecificationAndLinkedReference) {
  auto inv = app;
  inv.items.push_back({ref, Role::specification});
  const Function ext{"external", "v1", "log"};
  inv.items.push_back({ext, Role::external});
  const auto report = checkCoverage(inv, {mainFn, ref});
  EXPECT_TRUE(report.complete());
  EXPECT_TRUE(report.specification.contains(ref));
  EXPECT_TRUE(report.external.contains(ext));
  EXPECT_EQ(report.product.size(), 1u);
  inv.items[1].role = Role::product;
  EXPECT_FALSE(checkCoverage(inv, {mainFn}).complete());
  EXPECT_TRUE(checkCoverage(inv, {mainFn, ref}).complete());
}

TEST(Shield, RejectsMissingAmbiguousOrStaleEvidence) {
  EXPECT_FALSE(checkCoverage(app, {mainFn, mainFn}).complete());
  Function stale = mainFn;
  stale.build = "different flags";
  EXPECT_FALSE(checkCoverage(app, {stale}).complete());
  auto inv = app;
  Function other = mainFn;
  other.object = "other.o";
  inv.items.push_back({other, Role::product});
  EXPECT_FALSE(checkCoverage(inv, {mainFn}).complete());
  EXPECT_TRUE(checkCoverage(inv, {mainFn, other}).complete());
  inv.items.push_back({stale, Role::product});
  EXPECT_FALSE(checkCoverage(inv, {mainFn, other, stale}).complete());
}

TEST(Shield, StableGapsForMalformedInventory) {
  auto inv = app;
  inv.items.push_back({mainFn, Role::external});
  inv.items.push_back({ref, Role::unknown});
  inv.items.push_back({{}, Role::product});
  const auto report = checkCoverage(inv, {mainFn, {}});
  EXPECT_EQ(report.gaps.size(), 3u);
  std::reverse(inv.items.begin(), inv.items.end());
  EXPECT_EQ(report.gaps, checkCoverage(inv, {{}, mainFn}).gaps);
}

TEST(Shield, BronzeRequiresExplicitEvidence) {
  auto v = Verdict::stone();
  EXPECT_EQ(assess(app, {{mainFn, v, {}}}).level, Level::stone);
  v.bronze = "invalid flow";
  EXPECT_EQ(assess(app, {{mainFn, v, {}}}).level, Level::stone);
  v.bronze = "";
  EXPECT_EQ(assess(app, {{mainFn, v, {}}}).level, Level::bronze);
}

TEST(Shield, OnlyProvedWitnessRaisesSilver) {
  auto v = Verdict::stone();
  v.kind = Verdict::Kind::silver;
  for (auto status : {GoldResult::Status::notRun, GoldResult::Status::unknown,
                      GoldResult::Status::nonrestricting}) {
    v.gold.status = status;
    EXPECT_EQ(assess(app, {{mainFn, v, {}}}).level, Level::silver);
  }
  v.gold.status = GoldResult::Status::proved;
  v.sizeBound = 8;
  v.assumptions.insert("external call");
  auto report = assess(app, {{mainFn, v, {"n > 0"}}});
  EXPECT_EQ(report.level, Level::gold);
  const auto& saved = report.evidence.at(mainFn);
  EXPECT_EQ(saved.verdict, v);
  EXPECT_EQ(saved.preconditions.at(0), "n > 0");
}

TEST(Shield, PartialProofDoesNotCertifyUnrestrictedCalls) {
  auto v = Verdict::stone();
  v.kind = Verdict::Kind::silver;
  v.gold.status = GoldResult::Status::proved;
  v.provedFor = "x <= 4000";
  auto report = assess(app, {{mainFn, v, {}}});
  EXPECT_EQ(report.level, Level::stone);
  EXPECT_EQ(report.evidence.at(mainFn).verdict.provedFor, v.provedFor);
}

TEST(Shield, DiamondKeepsTheProductInventory) {
  auto inv = app;
  inv.items.push_back({ref, Role::specification});
  Verdict implementation, reference;
  implementation.kind = reference.kind = Verdict::Kind::silver;
  implementation.gold.status = GoldResult::Status::proved;
  implementation.diamond.emplace().proved = true;
  const std::vector<Evidence> results{{mainFn, implementation, {}}, {ref, reference, {}}};
  EXPECT_EQ(assess(inv, results).level, Level::gold);
  inv.items[1].role = Role::product;
  EXPECT_EQ(assess(inv, results).level, Level::silver);
}

TEST(Shield, MixedLevelsIdentifyEveryLimitingFunction) {
  auto inv = app;
  inv.items.push_back({ref, Role::product});
  auto v = Verdict::stone();
  v.kind = Verdict::Kind::silver;
  auto result = assess(inv, {{ref, v, {}}, {mainFn, Verdict::stone(), {}}});
  EXPECT_EQ(result.level, Level::stone);
  EXPECT_EQ(result.limiting, std::set<Function>{mainFn});
  EXPECT_EQ(assess(inv, {{ref, v, {}}, {mainFn, v, {}}}).limiting.size(), 2u);
  EXPECT_FALSE(assess(inv, {{ref, v, {}}}).level);
  for (auto failure : {Verdict::trust(), Verdict::notStone("loan")}) {
    auto blocked = assess(inv, {{ref, failure, {}}, {mainFn, v, {}}});
    EXPECT_TRUE(blocked.coverage.complete());
    EXPECT_FALSE(blocked.level);
    EXPECT_EQ(blocked.unverified, std::set<Function>{ref});
    EXPECT_TRUE(blocked.limiting.empty());
  }
}
}  // namespace
}  // namespace pork::shield
