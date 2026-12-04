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

// SLV-90: cbmc:s svar när cadical stannat vid konfliktgränsen (slutkod 6,
// "external SAT solver has provided an unexpected response").
namespace {

std::string cbmcJson(const std::string& statuses) {
  return R"([{"program": "CBMC"},
  {"messageText": "external SAT solver has provided an unexpected response", "messageType": "ERROR"},
  {"result": [)" + statuses + "]}]";
}

std::string prop(const std::string& description, const std::string& status) {
  return R"({"description": ")" + description + R"(", "property": "p", "status": ")" + status +
         R"(", "sourceLocation": {"file": "x.cpp", "line": "3"}})";
}

CbmcProver::Options limited(unsigned conflicts) {
  CbmcProver::Options o;
  o.solver = "cadical";
  o.conflicts = conflicts;
  return o;
}

}  // namespace

TEST(CbmcProver, ConflictLimitWithoutFindingsGivesNoAnswer) {
  auto r = CbmcProver::interpret(cbmcJson(prop("a", "SUCCESS") + "," + prop("b", "ERROR")), 6, limited(1000), false);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().gaveUpAt, 1000u);
  EXPECT_FALSE(r.error().timedOut);
  EXPECT_NE(r.error().message.find("gave up after 1000 conflicts (raise --silver-conflicts)"), std::string::npos);
}

TEST(CbmcProver, FindingsBeforeTheConflictLimitAreReported) {
  auto r = CbmcProver::interpret(
      cbmcJson(prop("overflow", "FAILURE") + "," + prop("a", "SUCCESS") + "," + prop("b", "ERROR")), 6,
      limited(1000), false);
  ASSERT_TRUE(r.has_value());
  ASSERT_EQ(r->size(), 1u);
  EXPECT_EQ((*r)[0].description, "overflow");
  EXPECT_EQ((*r)[0].line, 3u);
}

TEST(CbmcProver, ReachabilityAtTheConflictLimitGivesNoAnswer) {
  auto r = CbmcProver::interpret(cbmcJson(prop("pork: reached f 1", "FAILURE") + "," + prop("pork: reached f 2", "ERROR")),
                                 6, limited(1000), true);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().gaveUpAt, 1000u);
}

TEST(CbmcProver, SolverErrorWithoutAConflictLimitIsAnError) {
  auto r = CbmcProver::interpret(cbmcJson(prop("a", "ERROR")), 6, limited(0), false);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().gaveUpAt, 0u);
  EXPECT_NE(r.error().message.find("external SAT solver"), std::string::npos);
}

TEST(CbmcProver, ConflictLimitIsNotPartOfTheConfiguration) {
  EXPECT_EQ(CbmcProver(limited(0)).configuration(), CbmcProver(limited(1000)).configuration());
  EXPECT_EQ(CbmcProver(limited(1000)).conflictLimit(), 1000u);
}

// PR4 (granskning 2026-12-04): en oavgjord pork-markör är inget svar, också
// när en annan egenskap är FAILURE och utan konfliktgräns.
TEST(CbmcProver, UndecidedMarkerBesideAFailureGivesNoAnswer) {
  std::string json = R"([{"program": "CBMC"}, {"result": [)" + prop("pork: reached f 1", "FAILURE") + "," +
                     prop("pork: reached f 2", "ERROR") + "]}]";
  auto r = CbmcProver::interpret(json, 10, CbmcProver::Options{}, false);
  ASSERT_FALSE(r.has_value());
  EXPECT_NE(r.error().message.find("could not decide 'pork: reached f 2'"), std::string::npos);
}

TEST(CbmcProver, UndecidedOrdinaryPropertyBesideAFailureIsStillAFinding) {
  std::string json = R"([{"program": "CBMC"}, {"result": [)" + prop("overflow", "FAILURE") + "," +
                     prop("other", "UNKNOWN") + "]}]";
  auto r = CbmcProver::interpret(json, 10, CbmcProver::Options{}, false);
  ASSERT_TRUE(r.has_value());
  EXPECT_EQ(r->size(), 1u);
}

// Provers fynd 9: en felrad i utdatan säger mer än en gissning om minnet.
TEST(CbmcProverInterpret, UsageErrorIsNotBlamedOnMemory) {
  CbmcProver::Options o;
  o.memoryLimitMB = 4096;
  auto r = CbmcProver::interpret("Usage error!\n\n* *   CBMC 6.11.0 ...", 1, o, false);
  ASSERT_FALSE(r);
  EXPECT_NE(r.error().message.find("Usage error!"), std::string::npos);
  EXPECT_EQ(r.error().message.find("memory"), std::string::npos);
}

// Provers fynd 6: ett tomt svar kräver slutkod 0 och cProverStatus "success".
TEST(CbmcProverInterpret, ProvedNeedsExitZeroAndSuccess) {
  CbmcProver::Options o;
  std::string ok = R"([{"result": [{"status": "SUCCESS", "description": "x"}]}, {"cProverStatus": "success"}])";
  EXPECT_TRUE(CbmcProver::interpret(ok, 0, o, false));
  EXPECT_FALSE(CbmcProver::interpret(ok, 6, o, false));
  std::string bad = R"([{"result": [{"status": "SUCCESS", "description": "x"}]}, {"cProverStatus": "failure"}])";
  EXPECT_FALSE(CbmcProver::interpret(bad, 0, o, false));
}
