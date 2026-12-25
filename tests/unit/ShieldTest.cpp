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
  std::vector<Evidence> results{{mainFn, implementation, {}}, {ref, reference, {}}};
  EXPECT_EQ(assess(inv, results).level, Level::diamond);
  inv.items[1].role = Role::product;
  EXPECT_EQ(assess(inv, results).level, Level::silver);
  inv.items[1].role = Role::specification;
  // Diamond needs the postcondition proved too, and the whole domain: an
  // equivalence proved only for some inputs counts as Stone (SHD-8).
  results[0].verdict.diamond->proved = false;
  EXPECT_EQ(assess(inv, results).level, Level::gold);
  results[0].verdict.diamond->proved = true;
  results[0].verdict.gold = {};
  EXPECT_EQ(assess(inv, results).level, Level::silver);
  results[0].verdict.gold.status = GoldResult::Status::proved;
  results[0].verdict.provedFor = "x < 10";
  EXPECT_EQ(assess(inv, results).level, Level::stone);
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
  auto blocked = assess(inv, {{ref, Verdict::notStone("loan"), {}}, {mainFn, v, {}}});
  EXPECT_TRUE(blocked.coverage.complete());
  EXPECT_FALSE(blocked.level);
  EXPECT_EQ(blocked.unverified, std::set<Function>{ref});
  EXPECT_TRUE(blocked.limiting.empty());
}

// SHD-6: trusted code is part of the product without a level. It neither
// raises nor lowers the level, is never limiting, and a not-stone function
// still gives no level.
TEST(Shield, TrustedCodeHasNoLevelAndKeepsTheProductLevel) {
  auto inv = app;
  inv.items.push_back({ref, Role::product});
  auto silver = Verdict::stone();
  silver.kind = Verdict::Kind::silver;
  auto result = assess(inv, {{ref, Verdict::trust(), {}}, {mainFn, silver, {}}});
  EXPECT_EQ(result.level, Level::silver);
  EXPECT_EQ(result.trusted, std::set<Function>{ref});
  EXPECT_EQ(result.limiting, std::set<Function>{mainFn});
  EXPECT_TRUE(result.unverified.empty());
  EXPECT_EQ(assess(inv, {{ref, Verdict::trust(), {}}, {mainFn, Verdict::stone(), {}}}).level, Level::stone);
  // Nothing in the product was checked: no level.
  auto onlyTrusted = assess(inv, {{ref, Verdict::trust(), {}}, {mainFn, Verdict::trust(), {}}});
  EXPECT_TRUE(onlyTrusted.coverage.complete());
  EXPECT_FALSE(onlyTrusted.level);
  EXPECT_EQ(onlyTrusted.trusted.size(), 2u);
  auto rejected = assess(inv, {{ref, Verdict::trust(), {}}, {mainFn, Verdict::notStone("loan"), {}}});
  EXPECT_FALSE(rejected.level);
  EXPECT_EQ(rejected.unverified, std::set<Function>{mainFn});
}

// SHD-15: a library call of a product function is covered when the
// analysis saw it (classes 2 and 5) or the compiler emits it for the
// language (class 4); otherwise the function gives no level, named with
// the call. A trusted function's calls are vouched for with it (SHD-6).
TEST(Shield, LibraryCallsAreCoveredByWhatTheAnalysisSaw) {
  Evidence seen{mainFn, Verdict::stone(), {}, {"strlen", "_Znwm", "__cxa_throw"}, {"strlen"}};
  auto result = assess(app, {seen});
  EXPECT_EQ(result.level, Level::stone);
  EXPECT_TRUE(result.uncovered.empty());
  Evidence unseen{mainFn, Verdict::stone(), {}, {"strlen", "getenv"}, {"strlen"}};
  result = assess(app, {unseen});
  EXPECT_FALSE(result.level);
  EXPECT_EQ(result.uncovered.at(mainFn), std::vector<std::string>{"getenv"});
  EXPECT_EQ(result.unverified, std::set<Function>{mainFn});
  // Seen, by a function that is not Stone: no level, for the verdict's
  // reason; only a call the analysis did not see is listed.
  Evidence rejected{mainFn, Verdict::notStone("loan"), {}, {"strlen", "getenv"}, {"strlen"}};
  result = assess(app, {rejected});
  EXPECT_FALSE(result.level);
  EXPECT_EQ(result.unverified, std::set<Function>{mainFn});
  EXPECT_EQ(result.uncovered.at(mainFn), std::vector<std::string>{"getenv"});
  auto inv = app;
  inv.items.push_back({ref, Role::product});
  Evidence trusted{ref, Verdict::trust(), {}, {"getenv"}, {}};
  result = assess(inv, {trusted, {mainFn, Verdict::stone(), {}}});
  EXPECT_EQ(result.level, Level::stone);
  EXPECT_TRUE(result.uncovered.empty());
  EXPECT_TRUE(languageSupport("_ZdlPvm") && languageSupport("__gxx_personality_v0") && languageSupport("memcpy"));
  EXPECT_TRUE(languageSupport("__divti3") && !languageSupport("malloc") && !languageSupport("__fixdfti"));
}

TEST(Shield, LambdaNumbersDoNotDecideWhichCallsWereSeen) {
  // The compiler numbers a function's lambdas ($_N) in the order it
  // mangles them: the object may call std::all_of with the lambda the
  // analysis numbered $_1. Seen, as a lambda of the same function; not one
  // of another function, nor another std function.
  const std::string object = "_ZSt6all_ofIPKiZ5smallRKSt5arrayIiLm4EEE3$_0EbT_S7_T0_";
  const std::string analysis = "_ZSt6all_ofIPKiZ5smallRKSt5arrayIiLm4EEE3$_1EbT_S7_T0_";
  Evidence swapped{mainFn, Verdict::stone(), {}, {object}, {analysis}};
  auto result = assess(app, {swapped});
  EXPECT_EQ(result.level, Level::stone);
  EXPECT_TRUE(result.uncovered.empty());
  Evidence otherWriter{mainFn, Verdict::stone(), {}, {object},
                       {"_ZSt6all_ofIPKiZ5largeRKSt5arrayIiLm4EEE3$_0EbT_S7_T0_"}};
  EXPECT_FALSE(assess(app, {otherWriter}).level);
  Evidence otherCall{mainFn, Verdict::stone(), {}, {object},
                     {"_ZSt6any_ofIPKiZ5smallRKSt5arrayIiLm4EEE3$_0EbT_S7_T0_"}};
  EXPECT_FALSE(assess(app, {otherCall}).level);
}

TEST(Shield, ProjectCodeOutsideTheInventoryGivesNoLevel) {
  // An inline function of the project the product function reaches: no
  // level, also for a trusted function, and listed apart from uncovered.
  Evidence inlineHelper{mainFn, Verdict::stone(), {}, {}, {}, {"_Z5twicei"}};
  auto result = assess(app, {inlineHelper});
  EXPECT_FALSE(result.level);
  EXPECT_EQ(result.unlisted.at(mainFn), std::vector<std::string>{"_Z5twicei"});
  EXPECT_TRUE(result.uncovered.empty());
  EXPECT_EQ(result.unverified, std::set<Function>{mainFn});
  auto inv = app;
  inv.items.push_back({ref, Role::product});
  Evidence trusted{ref, Verdict::trust(), {}, {}, {}, {"_Z5twicei"}};
  result = assess(inv, {trusted, {mainFn, Verdict::stone(), {}}});
  EXPECT_FALSE(result.level);
  EXPECT_TRUE(result.trusted.empty());
  EXPECT_EQ(result.unverified, std::set<Function>{ref});
}

TEST(Shield, RuntimeIsSilverAndNeedsNoAnalysis) {
  auto inv = app;
  const Function copy{"runtime.o", "build-r", "memcpy"};
  inv.items.push_back({copy, Role::runtime});
  const auto coverage = checkCoverage(inv, {mainFn});
  EXPECT_TRUE(coverage.complete());
  EXPECT_TRUE(coverage.runtime.contains(copy));
  EXPECT_FALSE(coverage.product.contains(copy));
  // Below Silver the product limits; at Silver both; above it the runtime.
  EXPECT_EQ(assess(inv, {{mainFn, Verdict::stone(), {}}}).level, Level::stone);
  EXPECT_EQ(assess(inv, {{mainFn, Verdict::stone(), {}}}).limiting, std::set<Function>{mainFn});
  auto v = Verdict::stone();
  v.kind = Verdict::Kind::silver;
  EXPECT_EQ(assess(inv, {{mainFn, v, {}}}).limiting.size(), 2u);
  v.gold.status = GoldResult::Status::proved;
  auto gold = assess(inv, {{mainFn, v, {}}});
  EXPECT_EQ(gold.level, Level::silver);
  EXPECT_EQ(gold.limiting, std::set<Function>{copy});
  // A runtime does not stand in for an unverified product function.
  EXPECT_FALSE(assess(inv, {{mainFn, Verdict::notStone("loan"), {}}}).level);
}
}  // namespace
}  // namespace pork::shield
