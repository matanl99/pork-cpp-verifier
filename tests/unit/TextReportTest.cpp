#include "TextReport.hpp"

#include <gtest/gtest.h>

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

}  // namespace

TEST(TextReport, Stone) {
  EXPECT_EQ(functionLine(pork::Verdict::stone()).out, "a.cpp:3:5: ns::f: stone\n");
}

TEST(TextReport, StoneWithAssumptionsSorted) {
  auto v = pork::Verdict::stone();
  v.assumptions = {"std::fabs", "hypot"};
  EXPECT_EQ(functionLine(v).out, "a.cpp:3:5: ns::f: stone: assuming hypot, std::fabs\n");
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

TEST(TextReport, StoneNotSilverPutsAssumptionsLast) {
  auto v = pork::Verdict::stone();
  v.reason = "division by zero in a / b at x.cpp:4";
  v.assumptions = {"std::hypot"};
  EXPECT_EQ(functionLine(v).out,
            "a.cpp:3:5: ns::f: stone: not silver: division by zero in a / b at x.cpp:4; "
            "assuming std::hypot\n");
}

TEST(TextReport, WarningGoesToErrInCompilerFormat) {
  std::ostringstream out, err;
  pork::TextReport(out, err).warning({"a.cpp", 7, 9, "the condition has no effect"});
  EXPECT_EQ(out.str(), "");
  EXPECT_EQ(err.str(), "a.cpp:7:9: warning: the condition has no effect\n");
}

// --color=always: domordet och nyckelorden i färg, med tecken; resten oförändrat.
namespace {

Printed coloured(const pork::Verdict& v) {
  std::ostringstream out, err;
  pork::TextReport(out, err, true, true).function(fact(), v);
  return {out.str(), err.str()};
}

const std::string green = "\033[32m", red = "\033[31m", yellow = "\033[33m", reset = "\033[0m";

}  // namespace

TEST(TextReportColor, StoneBronzeSilverAreGreenWithCheck) {
  EXPECT_EQ(coloured(pork::Verdict::stone()).out, "a.cpp:3:5: ns::f: " + green + "✓ stone" + reset + "\n");
  auto bronze = pork::Verdict::stone();
  bronze.bronze = std::string();
  EXPECT_EQ(coloured(bronze).out, "a.cpp:3:5: ns::f: " + green + "✓ bronze" + reset + "\n");
  auto silver = pork::Verdict::stone();
  silver.kind = pork::Verdict::Kind::silver;
  silver.assumptions = {"hypot"};
  EXPECT_EQ(coloured(silver).out, "a.cpp:3:5: ns::f: " + green + "✓ silver" + reset + ": assuming hypot\n");
}

TEST(TextReportColor, NotStoneIsRedWithCross) {
  EXPECT_EQ(coloured(pork::Verdict::notStone("uses global")).out,
            "a.cpp:3:5: ns::f: " + red + "✗ not-stone" + reset + ": uses global\n");
}

TEST(TextReportColor, TrustedIsYellowWithQuestionMark) {
  EXPECT_EQ(coloured(pork::Verdict::trust()).out, "a.cpp:3:5: ns::f: " + yellow + "? trusted" + reset + "\n");
}

TEST(TextReportColor, FallenLevelAfterAPassingOneIsYellow) {
  auto notBronze = pork::Verdict::stone();
  notBronze.bronze = std::string("depends on b");
  EXPECT_EQ(coloured(notBronze).out, "a.cpp:3:5: ns::f: " + green + "✓ stone" + reset + ": " + yellow +
                                         "not bronze" + reset + ": depends on b\n");
  auto bronzeNotSilver = pork::Verdict::stone();
  bronzeNotSilver.bronze = std::string();
  bronzeNotSilver.reason = "overflow";
  EXPECT_EQ(coloured(bronzeNotSilver).out, "a.cpp:3:5: ns::f: " + green + "✓ bronze" + reset + ": " + yellow +
                                               "not silver" + reset + ": overflow\n");
}

TEST(TextReportColor, ErrorAndWarningAreBold) {
  std::ostringstream out, err;
  pork::TextReport report(out, err, false, true);
  report.warning({"a.cpp", 7, 9, "the condition has no effect"});
  report.violation(required(), pork::Verdict::notStone("uses global"));
  EXPECT_EQ(out.str(), "");
  EXPECT_EQ(err.str(), "a.cpp:7:9: \033[1;35mwarning:" + reset + " the condition has no effect\n" +
                           "a.cpp:3:5: \033[1;31merror:" + reset + " 'ns::f' is marked pork::stone but is " + red +
                           "✗ not-stone" + reset + ": uses global\n");
}

TEST(TextReportColor, EachStreamOnItsOwn) {
  std::ostringstream out, err;
  pork::TextReport report(out, err, true, false);
  report.function(fact(), pork::Verdict::stone());
  report.warning({"a.cpp", 7, 9, "w"});
  EXPECT_EQ(out.str(), "a.cpp:3:5: ns::f: " + green + "✓ stone" + reset + "\n");
  EXPECT_EQ(err.str(), "a.cpp:7:9: warning: w\n");
}
