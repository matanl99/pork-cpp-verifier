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
}  // namespace
}  // namespace pork::shield
