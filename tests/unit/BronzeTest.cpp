#include "Bronze.hpp"

#include <gtest/gtest.h>

namespace {
struct Bronze : testing::Test {
  pork::FactsMap facts;
  std::map<std::string, pork::Verdict> verdicts;
  pork::FunctionFacts& f = facts["price"];
  pork::Verdict& v = verdicts["price"];

  void SetUp() override {
    auto& g = f.flow.emplace();
    g.blocks.resize(1);
    g.entry = g.exit = 0;
    g.params = {"x"};
    g.outputs = {false};
    g.returnsValue = true;
    g.blocks[0].stmts.push_back({pork::FlowStmt::Kind::ret, {}, {pork::FlowValue::read("x")}, {}});
  }
};

TEST_F(Bronze, OptionalSummariesDoNotAwardBronze) {
  EXPECT_TRUE(pork::bronze(facts, verdicts, {}, false).empty());
  EXPECT_TRUE(pork::bronze(facts, verdicts, {}, true).contains("price"));
  EXPECT_FALSE(v.bronze.has_value());
}

TEST_F(Bronze, ChecksDeclaredRequirementsEvenWithoutAFlowReport) {
  f.declaresDepends = true;
  f.flow->requirements.push_back({"return", {"x"}, {}, {}});
  auto flows = pork::bronze(facts, verdicts, {}, false);
  EXPECT_TRUE(flows.at("price").known);
  EXPECT_EQ(v.bronze, "");
  f.flow->requirements.front().allowed.clear();
  pork::bronze(facts, verdicts, {}, false);
  ASSERT_TRUE(v.bronze.has_value());
  EXPECT_FALSE(v.bronze->empty());
}

TEST_F(Bronze, MissingGraphDoesNotSilentlyPass) {
  f.declaresDepends = true;
  f.flow.reset();
  pork::bronze(facts, verdicts, {}, false);
  EXPECT_EQ(v.bronze, "PORK_DEPENDS was not read");
}
}  // namespace
