#include "CbmcProver.hpp"

#include <gtest/gtest.h>

using pork::CbmcProver;

TEST(CbmcProver, MinisatIsBuiltInAndNeedsNoFlags) {
  EXPECT_TRUE(CbmcProver::solverFlags("minisat").empty());
  EXPECT_TRUE(CbmcProver::solverFlags("").empty());
}

TEST(CbmcProver, KnownSmtSolversUseTheirOwnFlag) {
  EXPECT_EQ(CbmcProver::solverFlags("z3"), std::vector<std::string>{"--z3"});
  EXPECT_EQ(CbmcProver::solverFlags("cvc5"), std::vector<std::string>{"--cvc5"});
  EXPECT_EQ(CbmcProver::solverFlags("bitwuzla"), std::vector<std::string>{"--bitwuzla"});
}

TEST(CbmcProver, AnythingElseIsAnExternalSatSolver) {
  EXPECT_EQ(CbmcProver::solverFlags("cadical"), (std::vector<std::string>{"--external-sat-solver", "cadical"}));
  EXPECT_EQ(CbmcProver::solverFlags("/opt/kissat"), (std::vector<std::string>{"--external-sat-solver", "/opt/kissat"}));
}

TEST(CbmcProver, SolverIsPartOfTheConfiguration) {
  CbmcProver::Options a, b;
  b.solver = "cadical";
  EXPECT_NE(CbmcProver(a).configuration(), CbmcProver(b).configuration());
}

TEST(CbmcProver, TimeoutIsNotPartOfTheConfiguration) {
  CbmcProver::Options a, b;
  b.timeoutSeconds = 600;
  EXPECT_EQ(CbmcProver(a).configuration(), CbmcProver(b).configuration());
  EXPECT_EQ(CbmcProver(b).timeoutSeconds(), 600u);
}

// Spåren tas bort ur cbmc:s JSON (ett motexempel kan vara över 100 MB), och
// bara de: andra fält, strängar som innehåller ordet och hakparenteser, och
// spår som innehåller strängar med hakparenteser hanteras.
TEST(CbmcProver, WithoutTracesDropsOnlyTheTraceArrays) {
  const std::string in =
      R"([{"result": [{"description": "a \"trace\": [x", "status": "FAILURE", "trace": [{"stepType": "input",)"
      R"( "values": [{"data": "]\"}"}]}, {"x": [1, [2]]}]}, {"status": "SUCCESS", "trace" : [ ]}]}])";
  const std::string want =
      R"([{"result": [{"description": "a \"trace\": [x", "status": "FAILURE", "trace": []}, {"status": "SUCCESS", "trace": []}]}])";
  EXPECT_EQ(CbmcProver::withoutTraces(in), want);
  EXPECT_EQ(CbmcProver::withoutTraces(R"({"traces": [1], "t": "trace"})"), R"({"traces": [1], "t": "trace"})");
}
