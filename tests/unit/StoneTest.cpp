#include "Stone.hpp"

#include <gtest/gtest.h>

TEST(Stone, PropagatesCStringRequirementsAcrossCallsWithoutDuplicates) {
  pork::FactsMap facts;
  for (const auto* name : {"a", "b", "c"}) facts[name].name = facts[name].usr = name;
  facts["a"].cStringForwards.push_back({"b", 1, 0, "input"});
  facts["b"].cStringForwards.push_back({"c", 2, 1, "label"});
  facts["c"].cStringParams.emplace(2, "text");

  for (int pass = 0; pass < 2; ++pass) {
    auto verdicts = pork::stone(facts, {});
    EXPECT_TRUE(verdicts.at("a").isStone());
    EXPECT_EQ(facts.at("a").requirements, (std::vector<std::string>{"C string 'input'"}));
    EXPECT_EQ(facts.at("b").requirements, (std::vector<std::string>{"C string 'label'"}));
  }
}

TEST(Stone, ReportsTheReasonBeforeHigherLevelsRun) {
  pork::FactsMap facts;
  auto& f = facts["bad"];
  f.name = f.usr = "bad";
  f.local = "rejected here";
  std::string reasons;
  auto verdicts = pork::stone(facts, {}, {}, &reasons);
  EXPECT_EQ(verdicts.at("bad").kind, pork::Verdict::Kind::notStone);
  EXPECT_TRUE(reasons.contains("rejected here")) << reasons;
}
