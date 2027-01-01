#include "Help.hpp"
#include "Reasons.hpp"
#include "TextReport.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <set>
#include <sstream>

namespace {

pork::FunctionFacts fact() {
  pork::FunctionFacts f;
  f.name = "ns::f";
  f.file = "a.cpp";
  f.line = 3;
  f.column = 5;
  return f;
}

struct Printed {
  std::string out;
  std::string err;
};

Printed functionLine(const pork::Verdict& v) {
  std::ostringstream out, err;
  pork::TextReport(out, err).function(fact(), v);
  return {out.str(), err.str()};
}

// The verdict line alone, without the lines under it (unchecked:, limit:).
std::string firstLine(const std::string& out) { return out.substr(0, out.find('\n') + 1); }

}  // namespace

TEST(TextReport, Stone) {
  EXPECT_EQ(functionLine(pork::Verdict::stone()).out, "a.cpp:3:5: ns::f: stone\n");
}

TEST(TextReport, AiOutputKeepsQualificationsAndUnmetLevels) {
  std::ostringstream out, err;
  pork::TextReport r(out, err);
  r.setSilver(true);
  r.setAiOutput(true);
  auto f = fact();
  auto v = pork::Verdict::stone();
  v.kind = pork::Verdict::Kind::silver;
  f.name = "unconditional";
  r.function(f, v);
  f.name = "scoped";
  v.provedFor = "x > 0";
  r.function(f, v);
  v.provedFor.clear();
  f.name = "bounded";
  v.sizeBound = 8;
  r.function(f, v);
  v.sizeBound = 0;
  f.name = "conditional";
  v.assumptions = {"output std::cout", "std::fabs", "std::vector size <= 8", pork::Assumption::contractOf("helper")};
  r.function(f, v);
  f.name = "no_post";
  r.setGold(true);
  v.assumptions.clear();
  r.function(f, v);
  f.name = "no_equivalence";
  r.setDiamond(true);
  v.gold.status = pork::GoldResult::Status::proved;
  r.function(f, v);
  r.finish();
  EXPECT_FALSE(out.str().contains("unconditional"));
  EXPECT_TRUE(out.str().contains("scoped: silver (proved for x > 0)"));
  EXPECT_TRUE(out.str().contains("bounded: silver (up to 8 elements)"));
  EXPECT_TRUE(out.str().contains("conditional: silver: assuming"));
  EXPECT_TRUE(out.str().contains("no_post: silver\n"));
  EXPECT_TRUE(out.str().contains("no_equivalence: gold\n"));
  EXPECT_TRUE(out.str().contains("trusted=1 io=1 bound=1 unknown=0 contract=1"));
}

TEST(TextReport, AiOutputGroupsReasonsEvenWithoutSummary) {
  std::ostringstream out, err;
  pork::TextReport r(out, err);
  r.setAiOutput(true);
  r.setSummary(false);
  auto f = fact();
  for (int i = 1; i <= 7; ++i) {
    f.name = "bad" + std::to_string(i);
    r.function(f, pork::Verdict::notStone("same reason"));
  }
  auto v = pork::Verdict::stone();
  v.bronze = "unexpected dependency";
  r.function(fact(), v);
  r.finish();
  EXPECT_EQ(out.str(), "7 functions: not-stone: same reason (a.cpp:3: bad1, a.cpp:3: bad2, a.cpp:3: bad3, "
                       "a.cpp:3: bad4, a.cpp:3: bad5, +2 more)\n"
                       "a.cpp:3: ns::f: stone: not bronze: unexpected dependency\n");
}

TEST(TextReport, StoneWithAssumptionsSorted) {
  auto v = pork::Verdict::stone();
  v.assumptions = {"std::fabs", "hypot"};
  EXPECT_EQ(functionLine(v).out, "a.cpp:3:5: ns::f: stone: assuming hypot, std::fabs\n");
}

// SLV-145: --silver-findings=all writes every finding under the verdict;
// without it the line alone.
TEST(TextReport, AllFindingsUnderTheVerdictOnlyWhenAsked) {
  auto v = pork::Verdict::stone();
  v.reason = "overflow in a + b at x.cpp:7 (+1 more)";
  v.findings = {"x.cpp:7: overflow in a + b", "x.cpp:8: division by zero in a / b"};
  EXPECT_EQ(functionLine(v).out, "a.cpp:3:5: ns::f: stone: not silver (error): overflow in a + b at x.cpp:7 (+1 more)\n");
  std::ostringstream out, err;
  pork::TextReport report(out, err);
  report.setAllFindings(true);
  report.function(fact(), v);
  EXPECT_EQ(out.str(),
            "a.cpp:3:5: ns::f: stone: not silver (error): overflow in a + b at x.cpp:7 (+1 more)\n"
            "  finding: x.cpp:7: overflow in a + b\n"
            "  finding: x.cpp:8: division by zero in a / b\n");
}

// SLV-150: the checks a function without a proof of its own left undone, on
// a line under its verdict; beyond the model when it reached a bound.
TEST(TextReport, UncheckedUnderTheVerdict) {
  auto v = pork::Verdict::stone();
  v.reason = "prover failed: cbmc timed out after 10 s";
  v.limitHit = true;
  v.unchecked = {"index (line 5)", "overflow (lines 7, 9)"};
  EXPECT_EQ(functionLine(v).out,
            "a.cpp:3:5: ns::f: stone: not silver (no answer): prover failed: cbmc timed out after 10 s [HLP-TIMEOUT-1]\n"
            "  unchecked: index (line 5), overflow (lines 7, 9)\n"
            "  limit: proof (cbmc): time 10 s; rerun with --silver-function=ns::f --silver-effort=thorough\n");
  v.reason = "loop proof reached the unrolling limit of 64 steps (raise --unwind) at x.cpp:7";
  v.unchecked = {"overflow (line 7)"};
  EXPECT_EQ(functionLine(v).out,
            "a.cpp:3:5: ns::f: stone: not silver (model limit): loop proof reached the unrolling limit of 64 steps (raise "
            "--unwind) at x.cpp:7\n"
            "  unchecked beyond the model: overflow (line 7)\n"
            "  limit: proof (cbmc): 64 steps; rerun with --silver-function=ns::f --unwind=128\n");
}

TEST(TextReport, Trusted) {
  EXPECT_EQ(functionLine(pork::Verdict::trust()).out, "a.cpp:3:5: ns::f: trusted\n");
}

TEST(TextReport, NotStone) {
  EXPECT_EQ(functionLine(pork::Verdict::notStone("uses global")).out,
            "a.cpp:3:5: ns::f: not-stone: uses global\n");
}

pork::FunctionFacts required() {
  pork::FunctionFacts f = fact();
  f.required = true;
  return f;
}

TEST(TextReport, ViolationGoesToErrInCompilerFormat) {
  std::ostringstream out, err;
  pork::TextReport(out, err).violation(required(), pork::Verdict::notStone("uses global"));
  EXPECT_EQ(out.str(), "");
  EXPECT_EQ(err.str(),
            "a.cpp:3:5: error: 'ns::f' is marked pork::stone but is not-stone: uses global\n");
}

TEST(TextReport, ViolationForTrustedSaysBodyNotAnalysed) {
  std::ostringstream out, err;
  pork::TextReport(out, err).violation(required(), pork::Verdict::trust());
  EXPECT_EQ(err.str(),
            "a.cpp:3:5: error: 'ns::f' is marked pork::stone but is trusted (body not analysed)\n");
}

// BRZ-6: ett krav i en funktion som inte är märkt pork::stone ger bara
// PORK_DEPENDS-felet.
TEST(TextReport, FlowRequirementViolationWithoutStoneMark) {
  std::ostringstream out, err;
  auto v = pork::Verdict::notStone("uses global");
  v.bronze = "the function is not Stone";
  pork::TextReport(out, err).violation(fact(), v);
  EXPECT_EQ(err.str(), "a.cpp:3:5: error: 'ns::f' does not meet PORK_DEPENDS: the function is not Stone\n");
}

TEST(TextReport, StrayRequirementGoesToErrInCompilerFormat) {
  std::ostringstream out, err;
  pork::TextReport(out, err).strayRequirement({"a.cpp", 4, 12, "the initializer of field 'Cfg::b'"});
  EXPECT_EQ(err.str(), "a.cpp:4:12: error: PORK_DEPENDS in the initializer of field 'Cfg::b' is outside a function body\n");
}

TEST(TextReport, Silver) {
  auto v = pork::Verdict::stone();
  v.kind = pork::Verdict::Kind::silver;
  v.assumptions = {"std::hypot"};
  EXPECT_EQ(functionLine(v).out, "a.cpp:3:5: ns::f: silver: assuming std::hypot\n");
}

// a proof within --vector-bound says so in the verdict, and with a
// prover note in the same parentheses.
TEST(TextReport, SilverUpToASizeBound) {
  auto v = pork::Verdict::stone();
  v.kind = pork::Verdict::Kind::silver;
  v.assumptions = {"std::vector size <= 16"};
  v.sizeBound = 16;
  EXPECT_EQ(functionLine(v).out, "a.cpp:3:5: ns::f: silver (up to 16 elements): assuming std::vector size <= 16\n");
  v.proverNote = "no answer with inputs of up to 32 elements, above --vector-bound";
  EXPECT_EQ(functionLine(v).out,
            "a.cpp:3:5: ns::f: silver (up to 16 elements; no answer with inputs of up to 32 elements, above "
            "--vector-bound): assuming std::vector size <= 16\n");
}

TEST(TextReport, SummaryCountsTheSilverUpToASizeBound) {
  std::ostringstream out, err;
  pork::TextReport r(out, err);
  auto silver = pork::Verdict::stone();
  silver.kind = pork::Verdict::Kind::silver;
  r.function(fact(), silver);
  silver.sizeBound = 16;
  r.function(fact(), silver);
  r.function(fact(), pork::Verdict::stone());
  r.finish();
  std::string s = out.str();
  EXPECT_EQ(s.substr(s.find("pork:")), "pork: 3 functions: 3 stone, 2 bronze, 2 silver (1 of them only up to a size bound), 0 not-stone\n");
}

// DIA-8 (--silver-via-equivalent): Silver for every length through the
// reference's proof is named in the verdict and counted in the summary.
TEST(TextReport, SilverViaEquivalent) {
  std::ostringstream out, err;
  pork::TextReport r(out, err);
  auto v = pork::Verdict::stone();
  v.kind = pork::Verdict::Kind::silver;
  v.assumptions = {"std::span"};
  v.silverVia = "sum_ref";
  EXPECT_EQ(functionLine(v).out, "a.cpp:3:5: ns::f: silver (via PORK_EQUIVALENT(sum_ref)): assuming std::span\n");
  r.function(fact(), v);
  r.function(fact(), pork::Verdict::stone());
  r.finish();
  std::string s = out.str();
  EXPECT_EQ(s.substr(s.find("pork:")),
            "pork: 2 functions: 2 stone, 1 bronze, 1 silver (1 of them via PORK_EQUIVALENT), 0 not-stone\n");
}

TEST(TextReport, BoundedGoldKeepsItsOwnLineAndNamesUnboundedSilverSeparately) {
  std::ostringstream out, err, json;
  pork::TextReport r(out, err);
  r.setGold(true);
  r.setVerdictsOut(&json);
  auto v = pork::Verdict::stone();
  v.kind = pork::Verdict::Kind::silver;
  v.gold.status = pork::GoldResult::Status::proved;
  v.sizeBound = 16;
  v.diamond.emplace().binding.name = "mask";
  v.silverVia = "mask";
  r.function(fact(), v);
  EXPECT_EQ(firstLine(out.str()), "a.cpp:3:5: ns::f: gold (up to 16 elements)\n");
  EXPECT_TRUE(out.str().contains("\n  note: Silver for every length via PORK_EQUIVALENT(mask) (DIA-8)\n"));
  EXPECT_TRUE(json.str().contains(R"("level": "gold")"));
  EXPECT_TRUE(json.str().contains(R"("size_bound": 16)"));
  EXPECT_TRUE(json.str().contains(R"("silver_via": "mask")"));
  out.str("");
  json.str("");
  v.silverVia.clear();
  r.function(fact(), v);
  EXPECT_FALSE(out.str().contains("Silver for every length"));
  EXPECT_TRUE(json.str().contains(R"("silver_via": "")"));
}

// SLV-89: a function the prover gave no answer for is counted with its level;
// the silver line counts the proved functions only (the 🚨 line on stderr
// counts and names the rest).
TEST(TextReport, SummaryCountsTheFunctionsWithoutAnAnswerAtTheirLevel) {
  std::ostringstream out, err;
  pork::TextReport r(out, err);
  auto timedOut = pork::Verdict::stone();
  timedOut.reason = "prover failed: cbmc timed out after 10 s (raise --silver-timeout)";
  auto found = pork::Verdict::stone();
  found.reason = "division by zero in a / b at x.cpp:4";
  auto bronzeTimedOut = timedOut;
  bronzeTimedOut.bronze = std::string();
  r.function(fact(), timedOut);
  r.function(fact(), timedOut);
  r.function(fact(), found);
  r.function(fact(), bronzeTimedOut);
  r.function(fact(), pork::Verdict::notStone("x"));
  r.finish();
  std::string s = out.str();
  EXPECT_EQ(s.substr(s.find("pork:")),
            "pork: 5 functions: 4 stone, 1 bronze, 1 not-stone\n");
}

TEST(TextReport, SummaryWithoutUnansweredFunctionsSaysNothingOfThem) {
  std::ostringstream out, err;
  pork::TextReport r(out, err);
  auto found = pork::Verdict::stone();
  found.reason = "division by zero in a / b at x.cpp:4";
  r.function(fact(), found);
  r.finish();
  std::string s = out.str();
  EXPECT_EQ(s.substr(s.find("pork:")), "pork: 1 function: 1 stone, 0 not-stone\n");
}

// STN-198: without --silver the report says once, on err, what Stone does
// not check; out is unchanged.
TEST(TextReport, StoneSaysWhatItLeavesToSilver) {
  std::ostringstream out, err;
  pork::TextReport r(out, err);
  r.function(fact(), pork::Verdict::stone());
  r.function(fact(), pork::Verdict::stone());
  r.finish();
  EXPECT_EQ(err.str(),
            "pork: stone checks lifetimes, loans and ownership, not values: index bounds, overflow, division by zero "
            "and other run-time errors are checked by --silver\n");
  std::string s = out.str();
  EXPECT_EQ(s.substr(s.find("pork:")), "pork: 2 functions: 2 stone, 0 not-stone\n");
}

TEST(TextReport, SilverRunSaysNothingOfWhatStoneLeaves) {
  for (bool silver : {true, false}) {
    std::ostringstream out, err;
    pork::TextReport r(out, err);
    r.setSilver(silver);
    if (silver) r.function(fact(), pork::Verdict::stone());  // a Silver run
    else r.function(fact(), pork::Verdict::notStone("uses a global"));  // nothing is Stone
    r.finish();
    EXPECT_EQ(err.str(), "") << silver;
  }
}

// SLV-149: the kind of a not silver answer, from its reason.
TEST(TextReport, NotSilverKindFromTheReason) {
  using pork::notSilverKind;
  EXPECT_EQ(notSilverKind("pork model limit: PORK_EQUIVALENT: reference sum_ptr is not Stone: unsupported expression"),
            "model limit");
  EXPECT_EQ(notSilverKind("PORK_EQUIVALENT: different observable results"), "error");
  EXPECT_EQ(notSilverKind("prover failed: PORK_EQUIVALENT: timeout: cbmc timed out after 10 s"), "no answer");
  EXPECT_EQ(notSilverKind("division by zero in a / b at x.cpp:4"), "error");
  EXPECT_EQ(notSilverKind("precondition of 'std::span::subspan': offset <= size() at a.cpp:24 (+1 more)"), "error");
  EXPECT_EQ(notSilverKind("postcondition of 'f' at a.cpp:3"), "error");
  EXPECT_EQ(notSilverKind("the operation of 'std::reduce' is not shown commutative and associative for all values: "
                          "the groupings and orders the standard allows ([numerics.defns]) may give other results at "
                          "a.cpp:9"),
            "not supported");
  EXPECT_EQ(notSilverKind("preconditions can never hold (PORK_PRE, leading asserts and invariants contradict each "
                          "other)"),
            "contradiction");
  EXPECT_EQ(notSilverKind("preconditions cannot hold within the model's bounds (--vector-bound 16): they need larger "
                          "inputs (raise --vector-bound), or contradict each other"),
            "model limit");
  EXPECT_EQ(notSilverKind("std::binary_search with NaN in search operands"), "model limit");
  EXPECT_EQ(notSilverKind("std::lower_bound with NaN in search operands at a.cpp:2"), "model limit");
  EXPECT_EQ(notSilverKind("std::upper_bound with NaN in search operands"), "model limit");
  EXPECT_EQ(notSilverKind("precondition of 'std::lower_bound': range is partitioned"), "error");
  EXPECT_EQ(notSilverKind("std::vector may grow beyond 24 elements (raise --vector-growth) at a.cpp:21"), "model limit");
  EXPECT_EQ(notSilverKind("loop proof reached the unrolling limit of 64 steps (raise --unwind) at a.cpp:5"), "model limit");
  EXPECT_EQ(notSilverKind("line 7 is never reached in the proof: it needs more than the model's bounds (--vector-bound, "
                          "--unwind) or is dead code"),
            "model limit");
  EXPECT_EQ(notSilverKind("std::vector of 100 elements at a.cpp:3 is larger than the model (24; raise --vector-bound "
                          "to 100)"),
            "model limit");
  EXPECT_EQ(notSilverKind("'g' does not fit the model (called at a.cpp:9)"), "model limit");
  EXPECT_EQ(notSilverKind("prover failed: cbmc timed out after 10 s (raise --silver-timeout)"), "no answer");
  EXPECT_EQ(notSilverKind("not proved in this run (not chosen by --silver-function)"), "no answer");
  EXPECT_EQ(notSilverKind("Silver does not handle std::to_chars other than (first, last, value) yet"), "not supported yet");
  EXPECT_EQ(notSilverKind("Silver does not handle 'g' yet"), "not supported yet");
  EXPECT_EQ(notSilverKind("no contract for 'g'"), "not supported");
  EXPECT_EQ(notSilverKind("relies on the unproven postcondition of 'g'"), "callee");
  EXPECT_EQ(notSilverKind("the comparator 'Less' is not shown to be a strict weak order (its order is not proved)"),
            "callee");
  // what the proof of a contract or a comparator found
  EXPECT_EQ(notSilverKind("does not satisfy the contract of 'Shape::area': division by zero at a.cpp:4"), "error");
  EXPECT_EQ(notSilverKind("does not satisfy the contract of 'Shape::area': prover failed: cbmc timed out"),
            "no answer");
  EXPECT_EQ(notSilverKind("the comparator 'Less' is not shown to be a strict weak order: assertion 'irreflexive' at "
                          "a.cpp:3"),
            "error");
}

TEST(TextReport, NotSilverNamesItsKind) {
  auto v = pork::Verdict::stone();
  v.reason = "std::vector may grow beyond 24 elements (raise --vector-growth) at x.cpp:21";
  EXPECT_EQ(firstLine(functionLine(v).out),
            "a.cpp:3:5: ns::f: stone: not silver (model limit): std::vector may grow beyond 24 elements (raise "
            "--vector-growth) at x.cpp:21\n");
}

TEST(TextReport, SummaryCountsTheKindsOfNotSilver) {
  std::ostringstream out, err;
  pork::TextReport r(out, err);
  r.setSilver(true);
  for (const char* reason : {"division by zero in a / b at x.cpp:4", "overflow at x.cpp:5",
                             "pork model limit: PORK_EQUIVALENT: reference signature mismatch",
                             "std::vector may grow beyond 24 elements (raise --vector-growth) at x.cpp:6",
                             "prover failed: cbmc timed out after 10 s (raise --silver-timeout)"}) {
    auto v = pork::Verdict::stone();
    v.reason = reason;
    r.function(fact(), v);
  }
  r.function(fact(), pork::Verdict::stone());  // not tried: no kind
  r.finish();
  EXPECT_EQ(err.str(), "pork: silver: 5 not silver: 2 errors, 2 model limits, 1 no answer\n");
}

TEST(TextReport, StoneNotSilverPutsAssumptionsLast) {
  auto v = pork::Verdict::stone();
  v.reason = "division by zero in a / b at x.cpp:4";
  v.assumptions = {"std::hypot"};
  EXPECT_EQ(functionLine(v).out,
            "a.cpp:3:5: ns::f: stone: not silver (error): division by zero in a / b at x.cpp:4; "
            "assuming std::hypot\n");
}

TEST(TextReport, WarningGoesToErrInCompilerFormat) {
  std::ostringstream out, err;
  pork::TextReport(out, err).warning({"a.cpp", 7, 9, "the condition has no effect"});
  EXPECT_EQ(out.str(), "");
  EXPECT_EQ(err.str(), "a.cpp:7:9: warning: the condition has no effect\n");
}

// --color=always: domordet i färg, emoji före namnet; nyckelorden feta med
// emoji; --verdict väljer emoji, ord eller båda.
namespace {

Printed coloured(const pork::Verdict& v, pork::VerdictStyle style = pork::VerdictStyle::both) {
  std::ostringstream out, err;
  pork::TextReport(out, err, true, true, style).function(fact(), v);
  return {out.str(), err.str()};
}

const std::string green = "\033[32m", red = "\033[31m", yellow = "\033[33m", bold = "\033[1m", reset = "\033[0m";
const std::string moai = "\U0001F5FF", third = "\U0001F949", second = "\U0001F948", goblin = "\U0001F47A",
                  box = "\U0001F4E6", hourglass = "\u23F3", stop = "\U0001F6D1", diamond = "\U0001F536",
                  boom = "\U0001F4A5", siren = "\U0001F6A8";

pork::Verdict bronze() {
  auto v = pork::Verdict::stone();
  v.bronze = std::string();
  return v;
}
pork::Verdict notBronze() {
  auto v = pork::Verdict::stone();
  v.bronze = std::string("depends on b");
  return v;
}
pork::Verdict notSilver(const std::string& why) {
  auto v = bronze();
  v.reason = why;
  return v;
}

}  // namespace

TEST(TextReportColor, StoneBronzeSilverAreGreenWithTheirEmoji) {
  EXPECT_EQ(coloured(pork::Verdict::stone()).out, moai + " a.cpp:3:5: ns::f: " + green + "stone" + reset + "\n");
  EXPECT_EQ(coloured(bronze()).out, third + " a.cpp:3:5: ns::f: " + green + "bronze" + reset + "\n");
  auto silver = pork::Verdict::stone();
  silver.kind = pork::Verdict::Kind::silver;
  silver.assumptions = {"hypot"};
  EXPECT_EQ(coloured(silver).out,
            second + " a.cpp:3:5: ns::f: " + green + "silver" + reset + ": assuming hypot\n");
}

TEST(TextReportColor, NotStoneIsRedTrustedIsYellow) {
  EXPECT_EQ(coloured(pork::Verdict::notStone("uses global")).out,
            goblin + " a.cpp:3:5: ns::f: " + red + "not-stone" + reset + ": uses global\n");
  EXPECT_EQ(coloured(pork::Verdict::trust()).out, box + " a.cpp:3:5: ns::f: " + yellow + "trusted" + reset + "\n");
}

TEST(TextReportColor, FallenLevelAfterAPassingOneIsBoldWithTheReachedLevelsEmoji) {
  EXPECT_EQ(coloured(notBronze()).out, moai + " a.cpp:3:5: ns::f: " + green + "stone" + reset + ": " + bold +
                                           "not bronze" + reset + ": depends on b\n");
  EXPECT_EQ(coloured(notSilver("overflow")).out, third + " a.cpp:3:5: ns::f: " + green + "bronze" + reset +
                                                     ": " + bold + "not silver" + reset + " (error): overflow\n");
}

TEST(TextReportColor, RedAndYellowOnlyAroundNotStoneAndTrusted) {
  for (const auto& v : {pork::Verdict::stone(), bronze(), notBronze(), notSilver("overflow"),
                        notSilver("prover failed: timeout after 10 s")}) {
    std::string out = coloured(v).out;
    EXPECT_EQ(out.find(red), std::string::npos) << out;
    EXPECT_EQ(out.find(yellow), std::string::npos) << out;
  }
}

TEST(TextReportColor, HourglassOnlyWhenTheProverGaveNoAnswer) {
  EXPECT_EQ(firstLine(coloured(notSilver("prover failed: timeout after 10 s")).out),
            third + " " + hourglass + " a.cpp:3:5: ns::f: " + green + "bronze" + reset + ": " + bold +
                "not silver" + reset + " (no answer): prover failed: timeout after 10 s\n");
  EXPECT_EQ(coloured(notSilver("overflow")).out.find(hourglass), std::string::npos);
  EXPECT_EQ(coloured(notSilver("Silver does not handle x yet")).out.find(hourglass), std::string::npos);
  EXPECT_EQ(coloured(notSilver("prover failed: timeout"), pork::VerdictStyle::word).out.find(hourglass),
            std::string::npos);
}

TEST(TextReportColor, ErrorWarningAndPorkOnErr) {
  std::ostringstream out, err;
  pork::TextReport report(out, err, false, true);
  report.warning({"a.cpp", 7, 9, "the condition has no effect"});
  report.violation(required(), pork::Verdict::notStone("uses global"));
  report.error("compilation failed");
  EXPECT_EQ(out.str(), "");
  EXPECT_EQ(err.str(), diamond + " a.cpp:7:9: " + bold + "warning:" + reset + " the condition has no effect\n" +
                           stop + " a.cpp:3:5: " + bold + "error:" + reset +
                           " 'ns::f' is marked pork::stone but is " + red + "not-stone" + reset + ": uses global\n" +
                           boom + " pork: compilation failed\n");
}

TEST(TextReportColor, VerdictEmojiLeavesOutTheWord) {
  using S = pork::VerdictStyle;
  EXPECT_EQ(coloured(pork::Verdict::stone(), S::emoji).out, moai + " a.cpp:3:5: ns::f:\n");
  EXPECT_EQ(coloured(notBronze(), S::emoji).out,
            moai + " a.cpp:3:5: ns::f: " + bold + "not bronze" + reset + ": depends on b\n");
  EXPECT_EQ(coloured(pork::Verdict::notStone("dereferences"), S::emoji).out, goblin + " a.cpp:3:5: ns::f: dereferences\n");
  EXPECT_EQ(firstLine(coloured(notSilver("prover failed: t"), S::emoji).out),
            third + " " + hourglass + " a.cpp:3:5: ns::f: " + bold + "not silver" + reset + " (no answer): prover failed: t\n");
  std::ostringstream out, err;
  pork::TextReport(out, err, true, true, S::emoji).warning({"a.cpp", 7, 9, "the condition has no effect"});
  EXPECT_EQ(err.str(), diamond + " a.cpp:7:9: the condition has no effect\n");
}

TEST(TextReportColor, VerdictWordLeavesOutTheEmoji) {
  using S = pork::VerdictStyle;
  EXPECT_EQ(coloured(notBronze(), S::word).out,
            "a.cpp:3:5: ns::f: " + green + "stone" + reset + ": " + bold + "not bronze" + reset + ": depends on b\n");
  std::ostringstream out, err;
  pork::TextReport(out, err, true, true, S::word).warning({"a.cpp", 7, 9, "w"});
  EXPECT_EQ(err.str(), "a.cpp:7:9: " + bold + "warning:" + reset + " w\n");
}

TEST(TextReportColor, WithoutColourEveryStyleIsThePlainLine) {
  for (auto style : {pork::VerdictStyle::both, pork::VerdictStyle::emoji, pork::VerdictStyle::word})
    for (const auto& v : {pork::Verdict::stone(), notBronze(), notSilver("prover failed: t"),
                          pork::Verdict::notStone("x"), pork::Verdict::trust()}) {
      std::ostringstream out, err, plainOut, plainErr;
      pork::TextReport(out, err, false, false, style).function(fact(), v);
      pork::TextReport(plainOut, plainErr).function(fact(), v);
      EXPECT_EQ(out.str(), plainOut.str());
    }
  EXPECT_EQ(pork::TextReport::porkPrefix(false, pork::VerdictStyle::emoji), "pork: ");
}

TEST(TextReportColor, EachStreamOnItsOwn) {
  std::ostringstream out, err;
  pork::TextReport report(out, err, true, false);
  report.function(fact(), pork::Verdict::stone());
  report.warning({"a.cpp", 7, 9, "w"});
  EXPECT_EQ(out.str(), moai + " a.cpp:3:5: ns::f: " + green + "stone" + reset + "\n");
  EXPECT_EQ(err.str(), "a.cpp:7:9: warning: w\n");
}

// SLV-89: funktionerna utan svar inom gränserna står sist, när main anropar finish().
TEST(TextReport, NoAnswerIsWrittenLastAndNamesTheCommand) {
  std::ostringstream out, err;
  pork::TextReport r(out, err);
  r.noAnswer({"fibonacci_recursive", "Box::get"});
  EXPECT_EQ(err.str(), "");
  r.finish();
  EXPECT_EQ(err.str(),
            "pork: silver: 2 functions got no answer within the limits: fibonacci_recursive, Box::get\n"
            "pork: silver: prove one alone with more time or memory: --silver-function=fibonacci_recursive "
            "--silver-effort=thorough (or raise --silver-timeout, --silver-budget or --silver-memory)\n");
  EXPECT_EQ(out.str(), "");
}

// With verdicts the line says of how many: `2 of the 3 functions`.
TEST(TextReport, NoAnswerSaysOfHowManyFunctions) {
  std::ostringstream out, err;
  pork::TextReport r(out, err);
  r.setSilver(true);
  r.function(fact(), pork::Verdict::stone());
  r.function(fact(), pork::Verdict::stone());
  r.function(fact(), pork::Verdict::stone());
  r.noAnswer({"f", "g"});
  r.finish();
  EXPECT_EQ(err.str().rfind("pork: silver: 2 of the 3 functions got no answer within the limits: f, g\n", 0), 0u)
      << err.str();
  std::ostringstream out1, err1;
  pork::TextReport one(out1, err1);
  one.setSilver(true);
  one.function(fact(), pork::Verdict::stone());
  one.noAnswer({"f"});
  one.finish();
  EXPECT_EQ(err1.str().rfind("pork: silver: 1 of 1 function got no answer within the limits: f\n", 0), 0u)
      << err1.str();
}

TEST(TextReport, NoAnswerShowsTenNames) {
  std::ostringstream out, err;
  pork::TextReport r(out, err);
  std::vector<std::string> names;
  for (int i = 0; i < 12; ++i) names.push_back("f" + std::to_string(i));
  r.noAnswer(names);
  r.finish();
  EXPECT_NE(err.str().find("12 functions got no answer within the limits: f0, f1"), std::string::npos);
  EXPECT_NE(err.str().find(", f9 (+2 more)\n"), std::string::npos);
  EXPECT_EQ(err.str().find("f10,"), std::string::npos);
}

TEST(TextReport, NothingIsWrittenWithoutFunctionsThatHadNoAnswer) {
  std::ostringstream out, err;
  pork::TextReport r(out, err);
  r.finish();
  EXPECT_EQ(err.str(), "");
}

// --summary=units: classes and files whose functions all reached Stone.
namespace {

pork::FunctionFacts member(const std::string& record, const std::string& name, const std::string& file) {
  pork::FunctionFacts f = fact();
  f.record = record;
  f.name = name;
  f.file = file;
  return f;
}

TEST(TextReport, UnitsCountMethodsBlockedByTheSameField) {
  std::ostringstream out, err;
  pork::TextReport r(out, err, false, false);
  r.setUnits(true);
  auto blocked = pork::Verdict::notStone("member of non-object type Base (field 'p' of Base has type int *)");
  r.function(member("Base", "Base::a", "a.cpp"), blocked);
  r.function(member("Base", "Base::b", "a.cpp"), blocked);
  r.function(member("Mixed", "Mixed::a", "a.cpp"), blocked);
  r.function(member("Mixed", "Mixed::b", "a.cpp"), pork::Verdict::notStone("reads 'g'"));
  r.function(member("Mixed", "Mixed::c", "a.cpp"), blocked);
  r.finish();
  EXPECT_NE(out.str().find("0/2  Base; all blocked by field Base::p (STN-7)"), std::string::npos);
  EXPECT_NE(out.str().find("0/3  Mixed; 2 blocked by field Base::p (STN-7)"), std::string::npos);
  EXPECT_EQ(out.str().find("a.cpp; "), std::string::npos);
}

std::string unitsSummary(bool units, bool color = false) {
  std::ostringstream out, err;
  pork::TextReport r(out, err, color, false);
  r.setUnits(units);
  auto withArray = pork::Verdict::stone();
  withArray.assumptions = {"type std::array"};
  r.function(member("ns::Ring", "ns::Ring::get", "ring.hpp"), withArray);
  r.function(member("ns::Ring", "ns::Ring::put", "ring.hpp"), pork::Verdict::stone());
  r.function(member("ns::Parser", "ns::Parser::count", "parser.cpp"), pork::Verdict::stone());
  r.function(member("ns::Parser", "ns::Parser::feed", "parser.cpp"), pork::Verdict::notStone("reads 'g'"));
  r.function(member("", "helper", "parser.cpp"), pork::Verdict::stone());
  // A trusted function is not Stone: its body is not analysed.
  r.function(member("ns::Io", "ns::Io::read", "io.cpp"), pork::Verdict::trust());
  r.finish();
  return out.str();
}

std::string summaryLines(const std::string& out) {
  std::string tail;
  std::istringstream lines(out);
  for (std::string line; std::getline(lines, line);)
    if (!line.starts_with("ring.hpp") && !line.starts_with("parser.cpp") && !line.starts_with("io.cpp"))
      tail += line + "\n";
  return tail;
}

}  // namespace

TEST(TextReport, UnitsListWhollyStoneClassesAndFilesFirstWithWhatTheyAssume) {
  EXPECT_EQ(summaryLines(unitsSummary(true)),
            "pork: classes: 1 of 3 wholly stone\n"
            "pork:  stone 2/2  ns::Ring; assuming std::array\n"
            "pork:        1/2  ns::Parser; all but ns::Parser::feed\n"
            "pork:        0/1  ns::Io; all but ns::Io::read\n"
            "pork: files: 1 of 3 wholly stone\n"
            "pork:  stone 2/2  ring.hpp; assuming std::array\n"
            "pork:        2/3  parser.cpp; all but ns::Parser::feed\n"
            "pork:        0/1  io.cpp; all but ns::Io::read\n"
            "pork: reasons: 1 own not-stone reason\n"
            "pork:  1  reads '\u2026'\n"
            "pork: 6 functions: 4 stone, 1 trusted, 1 not-stone\n");
}

TEST(TextReport, UnitsOnlyWhenAskedFor) {
  EXPECT_EQ(summaryLines(unitsSummary(false)), "pork: 6 functions: 4 stone, 1 trusted, 1 not-stone\n");
}

TEST(TextReportColor, UnitsMarkAWhollyStoneUnitWithTheMoai) {
  std::string out = summaryLines(unitsSummary(true, true));
  const std::string pig = "\U0001F437", moai = "\U0001F5FF", green = "\033[32m", reset = "\033[0m";
  EXPECT_NE(out.find(pig + "  " + moai + " " + green + "stone" + reset + " 2/2  ns::Ring;"), std::string::npos) << out;
  // As many columns as `🗿 stone` (2 + 1 + 5) where a unit is not whole.
  EXPECT_NE(out.find(pig + "           1/2  ns::Parser;"), std::string::npos) << out;
}

// --summary=units: the three most common kinds of the functions' own
// not-stone reasons, with names left out.
TEST(TextReport, ReasonShapeLeavesOutNamesAndTheExplanation) {
  EXPECT_EQ(pork::reasonShape("calls 'f<int>' with no definition in the analysed sources (trust it with 'f')"),
            "calls '…' with no definition in the analysed sources");
  // A parenthesis inside a type's template arguments is part of the type.
  EXPECT_EQ(pork::reasonShape("parameter 'h' has type std::function<int (int)> (not a value)"),
            "parameter '…' has type std::function<int (int)>");
}

TEST(TextReport, CommonReasonsCountOwnReasonsByKindAndLeaveOutACalleesPassedOn) {
  std::ostringstream out, err;
  pork::TextReport r(out, err);
  r.setUnits(true);
  auto no = [](const std::string& why) { return pork::Verdict::notStone(why); };
  r.function(member("", "a", "a.cpp"), no("uses variable 'g' with static storage"));
  r.function(member("", "b", "a.cpp"), no("uses variable 'h' with static storage"));
  r.function(member("", "c", "a.cpp"), no("loans: 'it' borrows a temporary (line 3)"));
  r.function(member("", "d", "a.cpp"), no("calls non-stone 'a'"));
  r.function(member("", "e", "a.cpp"), no("pointer arithmetic or ordering: ++"));
  r.function(member("", "f", "a.cpp"), no("something new about 'x'"));
  r.finish();
  std::string all = out.str();
  std::string reasons = all.substr(all.find("pork: reasons:"));
  EXPECT_EQ(reasons,
            "pork: reasons: 5 own not-stone reasons, the 3 most common of 4 kinds\n"
            "pork:  2  global (STN-22): uses variable '…' with static storage\n"
            "pork:  1  loans (STN-62): loans: '…' borrows a temporary\n"
            "pork:  1  something new about '…'\n"
            "pork: 6 functions: 6 not-stone\n");
}

// --progress: one line on err, written over in place and erased before the
// verdicts; without it nothing.
TEST(TextReport, ProgressIsOneLineOnErrErasedBeforeTheVerdicts) {
  std::ostringstream out, err;
  pork::TextReport r(out, err);
  r.setSilver(true);  // only the progress line on err
  r.setProgress(true);
  r.progress("analysed a.cpp", 1, 2);
  r.progress("analysed b.cpp", 2, 2);
  r.function(fact(), pork::Verdict::stone());
  r.finish();
  EXPECT_EQ(err.str(), "\r\033[Kpork: [1/2] analysed a.cpp\r\033[Kpork: [2/2] analysed b.cpp\r\033[K");
  EXPECT_EQ(out.str(), "a.cpp:3:5: ns::f: stone\npork: 1 function: 1 stone, 0 not-stone\n");
}

// The compiler's warnings for a unit start on a line of their own: the
// progress line is erased first and written again by the next progress().
TEST(TextReport, CompilerOutputErasesTheProgressLineFirst) {
  std::ostringstream out, err;
  pork::TextReport r(out, err);
  r.setProgress(true);
  r.progress("analysed a.cpp", 1, 2);
  r.compilerOutput("b.cpp:1:1: warning: w\n");
  r.progress("analysed b.cpp", 2, 2);
  r.finish();
  EXPECT_EQ(err.str(), "\r\033[Kpork: [1/2] analysed a.cpp\r\033[Kb.cpp:1:1: warning: w\n"
                       "\r\033[Kpork: [2/2] analysed b.cpp\r\033[K");
}

TEST(TextReport, NoProgressWithoutTheOption) {
  std::ostringstream out, err;
  pork::TextReport r(out, err);
  r.progress("analysed a.cpp", 1, 1);
  r.function(fact(), pork::Verdict::stone());
  EXPECT_EQ(err.str(), "");
}

// With emojis the summary is the pig line and one line per level, its
// emoji first; without them the one line as before.
TEST(TextReportColor, SummaryWithEmojisIsALevelALine) {
  std::ostringstream out, err;
  pork::TextReport r(out, err, true, true);
  auto silver = pork::Verdict::stone();
  silver.kind = pork::Verdict::Kind::silver;
  r.function(fact(), silver);
  r.function(fact(), silver);
  r.function(fact(), pork::Verdict::stone());
  r.function(fact(), pork::Verdict::notStone("x"));
  r.finish();
  std::string s = out.str();
  std::string summary = s.substr(s.find("\U0001F437"));
  // stone, bronze, silver: each counts the functions that reached it or a higher level
  EXPECT_EQ(summary, "\U0001F437 4 functions:\n" + moai + " 3 " + green + "stone" + reset + "\n" + third + " 2 " +
                         green + "bronze" + reset + "\n" + second + " 2 " + green + "silver" + reset + "\n" + goblin +
                         " 1 " + red + "not-stone" + reset + "\n");
}

// Not-stone always stands in the summary, also 0; trusted only when there is one.
TEST(TextReport, SummaryAlwaysCountsNotStone) {
  std::ostringstream out, err;
  pork::TextReport r(out, err);
  r.function(fact(), pork::Verdict::stone());
  r.function(fact(), pork::Verdict::stone());
  r.finish();
  EXPECT_EQ(out.str().substr(out.str().find("pork:")), "pork: 2 functions: 2 stone, 0 not-stone\n");
}

// The silver line counts the proved functions only: the note in brackets is
// about those, and says nothing of the functions without an answer.
TEST(TextReport, SummaryLeavesTheUnansweredOffTheSilverLine) {
  std::ostringstream out, err;
  pork::TextReport r(out, err);
  auto silver = pork::Verdict::stone();
  silver.kind = pork::Verdict::Kind::silver;
  silver.sizeBound = 16;
  r.function(fact(), silver);
  r.function(fact(), notSilver("prover failed: t"));
  r.function(fact(), pork::Verdict::trust());
  r.finish();
  EXPECT_EQ(out.str().substr(out.str().find("pork:")),
            "pork: 3 functions: 2 stone, 2 bronze, 1 silver (1 of them only up to a size bound), "
            "1 trusted, 0 not-stone\n");
}

TEST(TextReportColor, SummaryWithVerdictEmojiLeavesOutTheWords) {
  std::ostringstream out, err;
  pork::TextReport r(out, err, true, true, pork::VerdictStyle::emoji);
  r.function(fact(), pork::Verdict::stone());
  r.finish();
  std::string s = out.str();
  EXPECT_EQ(s.substr(s.find("\U0001F437")), "\U0001F437 1 function:\n" + moai + " 1\n" + goblin + " 0\n");
}

// SLV-89 with emojis: 🚨 before the line and its count in bold yellow (not
// red: no answer is no finding); ⏳ stays on each verdict line.
TEST(TextReportColor, NoAnswerStartsWithTheSiren) {
  std::ostringstream out, err;
  pork::TextReport r(out, err, true, true);
  r.noAnswer({"f"});
  r.finish();
  EXPECT_EQ(err.str().rfind(siren + " pork: silver: " + bold + yellow + "1 function got no answer within the limits" +
                                reset + ": f\n",
                            0),
            0u)
      << err.str();
}

TEST(TextReportColor, SummaryCountsTheFunctionsWithoutAnAnswerAtTheirLevel) {
  std::ostringstream out, err;
  pork::TextReport r(out, err, true, true);
  r.function(fact(), notSilver("prover failed: t"));
  r.function(fact(), pork::Verdict::stone());
  r.finish();
  std::string s = out.str();
  EXPECT_EQ(s.substr(s.find("\U0001F437")), "\U0001F437 2 functions:\n" + moai + " 2 " + green + "stone" + reset +
                                                "\n" + third + " 1 " + green + "bronze" + reset + "\n" + goblin +
                                                " 0 " + red + "not-stone" + reset + "\n");
}

// Help entries (docs/help/): a reason text that only one case gives names
// its entry; a text that more than one case can give names none.
TEST(HelpFor, EachEntryHasTheTextsItQuotes) {
  EXPECT_EQ(pork::helpFor("unsupported expression: ArraySubscriptExpr on a pointer"), "HLP-SPAN-1");
  EXPECT_EQ(pork::helpFor("pointer arithmetic or ordering: ++"), "HLP-SPAN-1");
  EXPECT_EQ(pork::helpFor("memcpy other than between whole objects: the first argument shall be &x (or an array x) "
                          "for a local or reference parameter x (STN-17, memcpy of a whole object)"),
            "HLP-MEMCPY-1");
  EXPECT_EQ(pork::helpFor("memmove other than between whole objects: the first argument shall be &x (or an array x) "
                          "for a local or reference parameter x (STN-17, memmove of a whole object)"),
            "HLP-MEMCPY-1");
  EXPECT_EQ(pork::helpFor("uses variable 'counter' with static storage"), "HLP-GLOBAL-1");
  EXPECT_EQ(pork::helpFor("side effect inside expression: ++ (only a local variable or value parameter of "
                          "arithmetic type may change inside an expression; 'counter' is not a local variable)"),
            "HLP-GLOBAL-1");
  EXPECT_EQ(pork::helpFor("side effect inside expression: ++ ('i' also occurs elsewhere in the expression)"),
            "HLP-EFFECT-1");
  EXPECT_EQ(pork::helpFor("loans: operands 's' and 's.items[*]' of the call to 'update' may be the same object "
                          "and one is changed"),
            "HLP-ALIAS-1");
  EXPECT_EQ(pork::helpFor("loans: calls 'Log::write', which reaches a polymorphic object and may change 'text[*]' "
                          "while 'text' borrows it and is used later (changed at line 14, used at line 15)"),
            "HLP-PORT-1");
  EXPECT_EQ(pork::helpFor("loans: calls 'Log::write' on 'log_', which reaches a polymorphic object and may change "
                          "'text[*]' while 'text' borrows it and is used later (changed at line 20, used at line 21)"),
            "HLP-PORT-1");
  EXPECT_EQ(pork::helpFor("loans: calls 'Log::write', which reaches a polymorphic object and may change 'v[*]' "
                          "while the task of 'f' may read it (STN-192)"),
            "");
  EXPECT_EQ(pork::helpFor("local variable 'l' has type Logger (field 'out' of Logger has type "
                          "std::vector<std::string> &)"),
            "HLP-REFFIELD-1");
  EXPECT_EQ(pork::helpFor("local variable 'w' has type W (field 'l' of W has type L (field 'out' of L has type "
                          "int &))"),
            "HLP-REFFIELD-1");
  EXPECT_EQ(pork::helpFor("local variable 'l' has type Logger (field 'out' of Logger has type Sink & (Sink is "
                          "polymorphic))"),
            "HLP-REFFIELD-1");
  EXPECT_EQ(pork::helpFor("precondition of 'std::unique_ptr<T[]>::operator[]': get() != nullptr at a.cpp:4 (+1 more)"),
            "HLP-UARRAY-1");
  EXPECT_EQ(pork::helpFor("precondition of 'std::unique_ptr<T[]>::operator[]': index < number of elements at a.cpp:4"),
            "HLP-UARRAY-1");
  EXPECT_EQ(pork::helpFor("new-expression outside the initializer of an owning field (STN-106)"), "HLP-OWN-1");
  EXPECT_EQ(pork::helpFor("the result depends on log_level, which PORK_DEPENDS does not allow"), "HLP-DEPENDS-1");
  EXPECT_EQ(pork::helpFor("audit depends on discount, which PORK_DEPENDS does not allow (+1 more)"),
            "HLP-DEPENDS-1");
  EXPECT_EQ(pork::helpFor("relies on the unproven postcondition of 'clamp'"), "HLP-RELIES-1");
  EXPECT_EQ(pork::helpFor("loop invariant: the postcondition of 'add_block' keeps its precondition at a.cpp:9"),
            "HLP-LOOPINV-1");
  EXPECT_EQ(pork::helpFor("prover failed: cbmc timed out after 10 s (raise --silver-timeout)"), "HLP-TIMEOUT-1");
  EXPECT_EQ(pork::helpFor("prover failed: esbmc timed out after 10 s (raise --silver-timeout)"), "HLP-TIMEOUT-1");
  EXPECT_EQ(pork::helpFor("prover failed: cbmc timed out after 10 s; the loop at line 2 runs as often as the inputs "
                          "say: a precondition that bounds them makes the proof smaller (SLV-16)"),
            "HLP-TIMEOUT-2");
  EXPECT_EQ(pork::helpFor("precondition of 'std::span::operator[]': index < size() at a.cpp:3 (with PORK_PRE(k <= n "
                          "&& n - k >= 4) in place of k + 4 <= n, which wraps around, the proof holds)"),
            "HLP-PRE-WRAP-1");
  EXPECT_EQ(pork::helpFor("precondition of 'room' at a.cpp:14 (+1 more) (with the body of 'reset' in place of its "
                          "contract the proof holds: its postcondition says too little)"),
            "HLP-POST-1");
  EXPECT_EQ(pork::helpFor("precondition of 'std::optional::operator->': has_value() at a.cpp:3"), "HLP-OPTIONAL-1");
  EXPECT_EQ(pork::helpFor("precondition of 'std::optional::operator*': has_value() at a.cpp:4 (+1 more)"),
            "HLP-OPTIONAL-1");
  EXPECT_EQ(pork::helpFor("std::optional::value throws std::bad_optional_access: !has_value() at a.cpp:5"),
            "HLP-OPTIONAL-1");
}

TEST(HelpFor, NoEntryRatherThanTheWrongOne) {
  // An element of an array with static storage: a global, not a pointer.
  EXPECT_EQ(pork::helpFor("unsupported expression: ArraySubscriptExpr"), "");
  // A structured binding may change in a statement of its own: the entry
  // for a change inside an expression, not the one for a global.
  EXPECT_EQ(pork::helpFor("side effect inside expression: ++ (only a local variable or value parameter of "
                          "arithmetic type may change inside an expression; 'a' is a structured binding)"),
            "HLP-EFFECT-1");
  // A field that is a value: the type does not end in &.
  EXPECT_EQ(pork::helpFor("local variable 'l' has type L (field 'p' of L has type int *)"), "");
  EXPECT_EQ(pork::helpFor("calls non-stone 'f'"), "");
  EXPECT_EQ(pork::helpFor("prover failed: cbmc ran out of memory"), "");
}

TEST(HelpFor, EveryEntryItNamesIsBuiltIn) {
  for (const std::string& id : pork::helpIds()) {
    std::optional<std::string_view> text = pork::helpEntry(id);
    ASSERT_TRUE(text.has_value()) << id;
    EXPECT_TRUE(text->starts_with("# " + id + ": ")) << id;
  }
}

// The other way: every built-in entry is named by a reason (helpFor), or
// is a note's, whose text names it where the note is made.
TEST(HelpFor, EveryBuiltInEntryIsNamed) {
  static const std::set<std::string> kNotes{"HLP-FAST-BREAK-1", "HLP-WHOLE-SPAN-1",
                                            "HLP-KEPT-SIZE-1"};  // SLV-142, SLV-125
  std::vector<std::string> named = pork::helpIds();
  for (const pork::HelpEntry& e : pork::helpEntries()) {
    std::string id(e.id);
    EXPECT_TRUE(std::ranges::find(named, id) != named.end() || kNotes.contains(id)) << id << " is named by no reason";
  }
}

TEST(TextReport, HelpEntryStandsLastOnTheLine) {
  EXPECT_EQ(functionLine(pork::Verdict::notStone("pointer arithmetic or ordering: ++")).out,
            "a.cpp:3:5: ns::f: not-stone: pointer arithmetic or ordering: ++ [HLP-SPAN-1]\n");
  // After the assumptions; one entry for each reason on the line.
  auto v = pork::Verdict::stone();
  v.bronze = "the result depends on k, which PORK_DEPENDS does not allow";
  v.reason = "prover failed: cbmc timed out after 10 s (raise --silver-timeout)";
  v.assumptions = {"std::vector"};
  EXPECT_EQ(firstLine(functionLine(v).out),
            "a.cpp:3:5: ns::f: stone: not bronze: the result depends on k, which PORK_DEPENDS does not allow; "
            "not silver (no answer): prover failed: cbmc timed out after 10 s (raise --silver-timeout); assuming std::vector "
            "[HLP-DEPENDS-1, HLP-TIMEOUT-1]\n");
  // A callee's reason passed on: the callee's line has it.
  EXPECT_EQ(functionLine(pork::Verdict::notStone("calls non-stone 'g'")).out,
            "a.cpp:3:5: ns::f: not-stone: calls non-stone 'g'\n");
}

TEST(TextReport, NoHelpEntryWithHintsOff) {
  std::ostringstream out, err;
  pork::TextReport r(out, err);
  r.setHints(false);
  r.function(fact(), pork::Verdict::notStone("pointer arithmetic or ordering: ++"));
  EXPECT_EQ(out.str(), "a.cpp:3:5: ns::f: not-stone: pointer arithmetic or ordering: ++\n");
}

TEST(TextReport, ReasonsFileNamesTheHelpEntry) {
  EXPECT_EQ(pork::describeReason("pointer arithmetic or ordering: ++").help, "HLP-SPAN-1");
  EXPECT_EQ(pork::describeReason("calls non-stone 'g'").help, "");
}

// SLV-142: a note is a hint on stderr at its place; --hints=no leaves it out.
TEST(TextReport, NoteGoesToErrAtItsPlace) {
  std::ostringstream out, err;
  pork::TextReport r(out, err);
  r.note({"a.cpp", 12, 5, "'step' does nothing once 's.done' holds [HLP-FAST-BREAK-1]"});
  EXPECT_EQ(out.str(), "");
  EXPECT_EQ(err.str(), "a.cpp:12:5: note: 'step' does nothing once 's.done' holds [HLP-FAST-BREAK-1]\n");
  std::ostringstream out2, err2;
  pork::TextReport q(out2, err2);
  q.setHints(false);
  q.note({"a.cpp", 12, 5, "'step' does nothing once 's.done' holds [HLP-FAST-BREAK-1]"});
  EXPECT_EQ(err2.str(), "");
}

// The summary lists Diamond after Gold, before trusted and not-stone, and
// counts a Diamond function in every level below it.
TEST(TextReport, SummaryListsDiamondAfterGold) {
  auto v = pork::Verdict::stone();
  v.kind = pork::Verdict::Kind::silver;
  v.gold.status = pork::GoldResult::Status::proved;
  v.diamond = pork::DiamondResult{};
  v.diamond->proved = true;
  std::ostringstream out, err;
  pork::TextReport report(out, err);
  report.setGold(true);
  report.setDiamond(true);
  report.function(fact(), v);
  report.finish();
  EXPECT_TRUE(out.str().ends_with("pork: 1 function: 1 stone, 1 bronze, 1 silver, 1 gold (1 of them not shown "
                                  "at-most-one), 1 diamond, 0 not-stone\n"))
      << out.str();
}

// GLD-7: the gold line counts the Gold functions whose return values per
// input are not shown at-most-one (multiple, unknown, unsupported or not
// asked); an at-most-one function is not counted, and no level changes.
TEST(TextReport, SummaryCountsGoldNotShownAtMostOne) {
  using U = pork::Verdict::Uniqueness;
  std::ostringstream out, err;
  pork::TextReport report(out, err);
  report.setGold(true);
  for (U u : {U::unique, U::multiple, U::unknown, U::unsupported, U::notRun}) {
    auto v = pork::Verdict::stone();
    v.kind = pork::Verdict::Kind::silver;
    v.gold.status = pork::GoldResult::Status::proved;
    v.uniqueness = u;
    report.function(fact(), v);
  }
  report.finish();
  EXPECT_TRUE(out.str().ends_with("pork: 5 functions: 5 stone, 5 bronze, 5 silver, 5 gold (4 of them not shown "
                                  "at-most-one), 0 not-stone\n"))
      << out.str();
}

// GLD-7: when every Gold function is at-most-one the gold line has no note.
TEST(TextReport, SummaryGoldAllAtMostOneHasNoNote) {
  auto v = pork::Verdict::stone();
  v.kind = pork::Verdict::Kind::silver;
  v.gold.status = pork::GoldResult::Status::proved;
  v.uniqueness = pork::Verdict::Uniqueness::unique;
  std::ostringstream out, err;
  pork::TextReport report(out, err);
  report.setGold(true);
  report.function(fact(), v);
  report.finish();
  EXPECT_TRUE(out.str().ends_with("pork: 1 function: 1 stone, 1 bronze, 1 silver, 1 gold, 0 not-stone\n"))
      << out.str();
}

// SLV-188: the limit under a verdict that is not silver for want of an
// answer, at a bound of the model, or for a form that is not translated.
// The provers are not run: the reasons and limitHit stand in for a timeout,
// a memory limit and a failed tool.
namespace {
std::string limitLine(const std::string& reason, bool limitHit = false, unsigned sizeBound = 0) {
  auto v = pork::Verdict::stone();
  v.reason = reason;
  v.limitHit = limitHit;
  v.sizeBound = sizeBound;
  std::string out = functionLine(v).out;
  std::size_t at = out.find("  limit: ");
  return at == std::string::npos ? std::string() : out.substr(at + 9, out.find('\n', at) - at - 9);
}
}  // namespace

TEST(TextReport, LimitOfATimeout) {
  EXPECT_EQ(limitLine("prover failed: cbmc timed out after 10 s (raise --silver-timeout)", true),
            "proof (cbmc): time 10 s; rerun with --silver-function=ns::f --silver-effort=thorough");
  EXPECT_EQ(limitLine("prover failed: esbmc timed out after 120 s (raise --silver-timeout)", true),
            "proof (esbmc): time 120 s; rerun with --silver-function=ns::f --silver-timeout=240");
}

TEST(TextReport, LimitOfMemoryAndConflicts) {
  EXPECT_EQ(limitLine("prover failed: cbmc ran out of memory at 4096 MB (raise --silver-memory)", true),
            "proof (cbmc): memory 4096 MB; rerun with --silver-function=ns::f --silver-memory=8192");
  EXPECT_EQ(limitLine("prover failed: solver gave up after 1000 conflicts (raise --silver-conflicts)", true),
            "proof (cbmc): 1000 conflicts; rerun with --silver-function=ns::f --silver-conflicts=2000");
}

// SLV-188: the stop as data gives the line, whatever the message says; a
// reason the stop no longer starts is read as before.
TEST(TextReport, LimitFromTheStopNotTheWording) {
  auto line = [](const std::string& reason, pork::ProverStop stop) {
    auto v = pork::Verdict::stone();
    v.reason = reason;
    v.limitHit = stop.limit;
    v.stop = std::move(stop);
    std::string out = functionLine(v).out;
    std::size_t at = out.find("  limit: ");
    return at == std::string::npos ? std::string() : out.substr(at + 9, out.find('\n', at) - at - 9);
  };
  const std::string worded = "prover failed (reachability self-test): the run was stopped";
  EXPECT_EQ(line(worded, {"reachability", "esbmc", true, 3, 0, 0, 0, worded}),
            "reachability (esbmc): time 3 s; rerun with --silver-function=ns::f --silver-effort=thorough");
  EXPECT_EQ(line(worded, {"reachability", "esbmc", true, 0, 3, 0, 0, worded}),
            "reachability (pork): time 3 s; rerun with --silver-function=ns::f --silver-budget=6");
  const std::string selfTest = "prover failed (precondition self-test): out of time";
  EXPECT_EQ(line(selfTest, {"self-test", "cbmc", true, 0, 0, 4096, 0, selfTest}),
            "self-test (cbmc): memory 4096 MB; rerun with --silver-function=ns::f --silver-memory=8192");
  EXPECT_EQ(line("prover failed: something else", {"proof", "cbmc", false, 0, 0, 0, 0, "prover failed: something else"}),
            "proof (cbmc): tool error, not a limit of the model");
  // Another reason than the stop's: the wording is read.
  EXPECT_EQ(line("prover failed: cbmc timed out after 10 s (raise --silver-timeout)",
                 {"reachability", "esbmc", true, 3, 0, 0, 0, worded}),
            "proof (cbmc): time 10 s; rerun with --silver-function=ns::f --silver-effort=thorough");
}

// A tool that failed is no limit: more time or memory is not the advice.
TEST(TextReport, ToolErrorIsNoTimeout) {
  EXPECT_EQ(limitLine("prover failed: cbmc failed (exit 139)"), "proof (cbmc): tool error, not a limit of the model");
  EXPECT_EQ(limitLine("prover failed: cbmc not found"), "proof (cbmc): tool error, not a limit of the model");
}

TEST(TextReport, LimitOfTheModel) {
  EXPECT_EQ(limitLine("pork model limit: PORK_EQUIVALENT: reference sum_ptr is not Stone: unsupported expression"),
            "selection (pork): not run");
  EXPECT_EQ(limitLine("loop proof reached the unrolling limit of 64 steps (raise --unwind or --max-array-unwind) at x.cpp:5"),
            "proof (cbmc): 64 steps; raise --max-array-unwind");
  EXPECT_EQ(limitLine("std::string may grow beyond 24 characters (raise --vector-growth) at x.cpp:3"),
            "proof (cbmc): 24 characters; rerun with --silver-function=ns::f --vector-growth=48");
  EXPECT_EQ(limitLine("line 5 is never reached in the proof: it needs more than the model's bounds (--vector-bound, "
                      "--unwind) or is dead code",
                      false, 16),
            "reachability (cbmc): bounds 16 elements; rerun with --silver-function=ns::f --vector-bound=32");
  EXPECT_EQ(limitLine("Silver does not handle std::span from an array of 64 elements above --vector-bound + "
                      "--vector-growth yet"),
            "translation (pork): 64 elements; rerun with --silver-function=ns::f --vector-bound=64");
  // The size of a span is in its type, the length of a string in characters.
  EXPECT_EQ(limitLine("Silver does not handle std::span<const unsigned char, 48> with extent 48 above --vector-bound + "
                      "--vector-growth yet"),
            "translation (pork): 48 elements; rerun with --silver-function=ns::f --vector-bound=48");
  EXPECT_EQ(limitLine("Silver does not handle std::string(b.data(), r.ptr) of up to 40 characters, above "
                      "--vector-bound + --vector-growth yet"),
            "translation (pork): 40 characters; rerun with --silver-function=ns::f --vector-bound=40");
  // --vector-bound is an unsigned, with --vector-growth added to it: the
  // largest size that gets the advice is half its range.
  EXPECT_EQ(limitLine("Silver does not handle std::span<const unsigned char, 2147483647> with extent 2147483647 above "
                      "--vector-bound + --vector-growth yet"),
            "translation (pork): 2147483647 elements; rerun with --silver-function=ns::f --vector-bound=2147483647");
  EXPECT_EQ(limitLine("Silver does not handle std::span<const unsigned char, 2147483648> with extent 2147483648 above "
                      "--vector-bound + --vector-growth yet"),
            "translation (pork): 2147483648 elements");
  EXPECT_EQ(limitLine("Silver does not handle std::span<const unsigned char, 4294967296> with extent 4294967296 above "
                      "--vector-bound + --vector-growth yet"),
            "translation (pork): 4294967296 elements");
}

// A size no option holds: the line and --verdicts-out name no option.
TEST(TextReport, LimitOfASizeNoOptionHolds) {
  auto v = pork::Verdict::stone();
  v.reason = "Silver does not handle std::span<const unsigned char, 4294967296> with extent 4294967296 above "
             "--vector-bound + --vector-growth yet";
  std::ostringstream out, err, json;
  pork::TextReport report(out, err);
  report.setVerdictsOut(&json);
  report.function(fact(), v);
  EXPECT_NE(json.str().find("\"kind\": \"elements\", \"value\": 4294967296, \"unit\": \"elements\", "
                            "\"option\": \"\", \"rerun\": \"\"}"),
            std::string::npos)
      << json.str();
  EXPECT_NE(out.str().find("  limit: translation (pork): 4294967296 elements\n"), std::string::npos) << out.str();
}

// --verdicts-out (docs/verdicts.md): an event line per safety proof, with
// its result, and none without the file.
TEST(TextReport, ProofEventsGoToTheVerdictsFile) {
  std::ostringstream out, err, json;
  pork::TextReport report(out, err);
  report.proofFinished(fact(), std::vector<pork::ProofFailure>{});
  report.setVerdictsOut(&json);
  report.proofFinished(fact(), std::vector<pork::ProofFailure>{});
  report.proofFinished(fact(), std::vector<pork::ProofFailure>{pork::ProofFailure{"division by zero", "a.cpp", 3, {}}});
  report.proofFinished(fact(), std::unexpected(pork::ProverError{"timed out after 10 s", true}));
  EXPECT_EQ(json.str(),
            "{\"event\": \"proof\", \"name\": \"ns::f\", \"loc\": \"a.cpp:3:5\", \"result\": \"no error\"}\n"
            "{\"event\": \"proof\", \"name\": \"ns::f\", \"loc\": \"a.cpp:3:5\", \"result\": \"error\"}\n"
            "{\"event\": \"proof\", \"name\": \"ns::f\", \"loc\": \"a.cpp:3:5\", \"result\": \"no answer\"}\n");
  EXPECT_EQ(out.str(), "");
}

TEST(TextReport, LimitOfAFormNotTranslatedAndOfAFunctionNotChosen) {
  EXPECT_EQ(limitLine("Silver does not handle std::unique_ptr to a polymorphic type yet"),
            "translation (pork): not translated");
  EXPECT_EQ(limitLine("not proved in this run (not chosen by --silver-function)"),
            "selection (pork): not run; rerun with --silver-function=ns::f");
}

// A finding is no limit: no line.
TEST(TextReport, NoLimitForAFinding) {
  EXPECT_EQ(limitLine("division by zero in a / b at x.cpp:4"), "");
  EXPECT_EQ(limitLine("calls non-stone 'g'"), "");
}

// SLV-145: --verdicts-out has every finding in parts, also without
// --silver-findings=all, with what is in parentheses and under the verdict
// line as fields.
TEST(TextReport, FindingsInVerdictsOut) {
  auto v = pork::Verdict::stone();
  v.reason = "precondition of 'std::string::operator[]': index <= size() at x.cpp:19 (prove it, or use at() to throw "
             "std::out_of_range instead) (+1 more)";
  v.findings = {"x.cpp:17: std::ostringstream may grow beyond 24 characters (raise --vector-growth)",
                "x.cpp:19: precondition of 'std::string::operator[]': index <= size() (prove it, or use at() to throw "
                "std::out_of_range instead)"};
  v.findingParts = {{"/src/x.cpp", 17, "std::ostringstream may grow beyond 24 characters (raise --vector-growth)", ""},
                    {"/src/x.cpp", 19, "precondition of 'std::string::operator[]': index <= size()",
                     "prove it, or use at() to throw std::out_of_range instead"}};
  v.unchecked = {"pointer (line 19)"};
  v.modelInputs = "    a.size() = 0\n    (inputs not shown: this)\n";
  std::ostringstream out, err, json;
  pork::TextReport report(out, err);
  report.setVerdictsOut(&json);
  report.function(fact(), v);
  const std::string j = json.str();
  EXPECT_NE(j.find("\"not_silver\": \"error\""), std::string::npos) << j;
  EXPECT_NE(j.find("\"findings\": [{\"file\": \"/src/x.cpp\", \"line\": 17, \"text\": \"std::ostringstream may grow "
                   "beyond 24 characters (raise --vector-growth)\", \"kind\": \"model limit\"}, {\"file\": "
                   "\"/src/x.cpp\", \"line\": 19, \"text\": \"precondition of 'std::string::operator[]': index <= "
                   "size()\", \"kind\": \"error\", \"advice\": \"prove it, or use at() to throw std::out_of_range "
                   "instead\"}]"),
            std::string::npos)
      << j;
  EXPECT_NE(j.find("\"unchecked\": [\"pointer (line 19)\"]"), std::string::npos) << j;
  EXPECT_NE(j.find("\"model_inputs\": [\"a.size() = 0\", \"(inputs not shown: this)\"]"), std::string::npos) << j;
  // The report itself is the same: the list is written only when asked for.
  EXPECT_EQ(out.str().find("  finding: "), std::string::npos);
}

// A verdict with no finding has the lists, empty, and no kind.
TEST(TextReport, NoFindingsInVerdictsOutWhenSilver) {
  std::ostringstream out, err, json;
  pork::TextReport report(out, err);
  report.setVerdictsOut(&json);
  auto v = pork::Verdict::stone();
  v.kind = pork::Verdict::Kind::silver;
  report.function(fact(), v);
  const std::string j = json.str();
  EXPECT_NE(j.find("\"findings\": [], \"unchecked\": [], \"help\": []"), std::string::npos) << j;
  EXPECT_EQ(j.find("\"not_silver\""), std::string::npos) << j;
  EXPECT_EQ(j.find("\"model_inputs\""), std::string::npos) << j;
}

// --verdicts-out carries the same limit as the line.
TEST(TextReport, LimitInVerdictsOut) {
  auto v = pork::Verdict::stone();
  v.reason = "prover failed: cbmc timed out after 10 s (raise --silver-timeout)";
  v.limitHit = true;
  std::ostringstream out, err, json;
  pork::TextReport report(out, err);
  report.setVerdictsOut(&json);
  report.function(fact(), v);
  EXPECT_NE(json.str().find("\"limit\": {\"phase\": \"proof\", \"tool\": \"cbmc\", \"kind\": \"time\", \"value\": 10, "
                            "\"unit\": \"s\", \"option\": \"--silver-timeout\", \"rerun\": \"--silver-function=ns::f "
                            "--silver-effort=thorough\"}"),
            std::string::npos)
      << json.str();
  EXPECT_NE(out.str().find("  limit: proof (cbmc): time 10 s; rerun with --silver-function=ns::f --silver-effort=thorough\n"),
            std::string::npos);
}

// SLV-192: a timeout that names a product of two values has its own help page.
TEST(TextReport, HelpForATimeoutOnAProduct) {
  EXPECT_EQ(pork::helpFor("prover failed: cbmc timed out after 10 s (raise --silver-timeout); the product at line 5 "
                          "multiplies two values that the inputs choose: a precondition that bounds one of them "
                          "makes the proof smaller (SLV-192)"),
            "HLP-TIMEOUT-3");
}

// SLV-249: the proved declared exit before the assumptions.
TEST(TextReport, ProvedExitIsShownBeforeTheAssumptions) {
  pork::Verdict v = pork::Verdict::stone();
  v.kind = pork::Verdict::Kind::silver;
  v.provedExitType = "std::runtime_error";
  v.provedExitGuard = "n < 0";
  v.assumptions = {"throws std::runtime_error"};
  EXPECT_EQ(functionLine(v).out,
            "a.cpp:3:5: ns::f: silver (throws std::runtime_error if n < 0): assuming throws std::runtime_error\n");
}

// SLV-261: the heap line under a verdict of Silver or above, and the JSON
// fields only with --heap.
TEST(TextReport, HeapLineAndFields) {
  auto v = pork::Verdict::stone();
  v.kind = pork::Verdict::Kind::silver;
  v.sizeBound = 16;
  v.heapShown = true;
  v.heapBound = 48;
  v.heapUpToSize = true;
  std::ostringstream out, err, json;
  pork::TextReport report(out, err);
  report.setSilver(true);
  report.setHeap(true);
  report.setVerdictsOut(&json);
  report.function(fact(), v);
  EXPECT_NE(out.str().find("\n  heap <= 48 bytes (requested, up to 16 elements)\n"), std::string::npos) << out.str();
  EXPECT_NE(json.str().find("\"heap_bound\": 48, \"heap_unknown\": null"), std::string::npos) << json.str();

  v.heapBound.reset();
  v.heapUnknown = "std::map::insert at a.cpp:7 (in add) is not counted yet";
  std::ostringstream out2, err2, json2;
  pork::TextReport unknown(out2, err2);
  unknown.setSilver(true);
  unknown.setHeap(true);
  unknown.setVerdictsOut(&json2);
  unknown.function(fact(), v);
  EXPECT_NE(out2.str().find("\n  heap unknown (std::map::insert at a.cpp:7 (in add) is not counted yet)\n"),
            std::string::npos)
      << out2.str();
  EXPECT_NE(json2.str().find("\"heap_bound\": null, \"heap_unknown\": \"std::map::insert"), std::string::npos)
      << json2.str();

  // Below Silver: no line, both fields null; without --heap no fields.
  auto stone = pork::Verdict::stone();
  std::ostringstream out3, err3, json3;
  pork::TextReport below(out3, err3);
  below.setHeap(true);
  below.setVerdictsOut(&json3);
  below.function(fact(), stone);
  EXPECT_EQ(out3.str().find("heap"), std::string::npos) << out3.str();
  EXPECT_NE(json3.str().find("\"heap_bound\": null, \"heap_unknown\": null"), std::string::npos) << json3.str();
  std::ostringstream out4, err4, json4;
  pork::TextReport off(out4, err4);
  off.setVerdictsOut(&json4);
  off.function(fact(), stone);
  EXPECT_EQ(json4.str().find("heap_"), std::string::npos) << json4.str();
}
