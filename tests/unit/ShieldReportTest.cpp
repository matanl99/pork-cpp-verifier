#include "ShieldReport.hpp"

#include <gtest/gtest.h>
#include <llvm/Support/JSON.h>

#include <sstream>

namespace pork::shield {
namespace {

ShieldResult sample() {
  ShieldResult r;
  r.artifact = "abc";
  r.complete = true;
  r.level = Level::silver;
  r.trustedFunctions = {"half", "raw"};
  r.trustedFields = {"Node::next"};
  r.declaredEffects = {{"raw", "reads its arguments"}};
  r.contracts = {{"half", ShieldResult::Contract{"half.contracts.c", "0123"}}, {"other", std::nullopt}};
  r.std = ShieldResult::Std{"libstdc++", {"libstdc++ 16", "glibc 2.44"}, {"libc.a(strlen.o)"}, {"std::impl()"}};
  r.libraryCalls = {{"strlen", {"length"}}, {"std::vector<int>::size() const", {"count", "length"}}};
  ShieldResult::Row row;
  row.name = "length";
  row.status = "silver";
  row.assumesContract = true;
  r.rows.push_back(row);
  return r;
}

// The first line of the text report and its last line.
std::pair<std::string, std::string> verdictLines(const ShieldResult& r) {
  std::ostringstream text;
  writeText(text, r, /*color=*/false);
  std::string s = text.str(), last;
  std::istringstream lines(s);
  std::string first, line;
  std::getline(lines, first);
  while (std::getline(lines, line))
    if (!line.empty()) last = line;
  return {first, last};
}

llvm::json::Object json(const ShieldResult& r) {
  std::string out;
  llvm::raw_string_ostream os(out);
  writeJson(os, r);
  auto parsed = llvm::json::parse(os.str());
  EXPECT_TRUE(static_cast<bool>(parsed));
  return std::move(*parsed->getAsObject());
}

// The count the verdict line gives for `what` (`2 trusted functions`), or 0.
unsigned countOf(const std::string& line, const std::string& what) {
  for (const auto& form : {what + "s", what}) {
    auto at = line.find(" " + form);
    while (at != std::string::npos) {
      const auto end = at + 1 + form.size();
      if (end == line.size() || line[end] == ',') {
        auto start = line.rfind(' ', at - 1);
        return static_cast<unsigned>(std::stoul(line.substr(start + 1, at - start - 1)));
      }
      at = line.find(" " + form, at + 1);
    }
  }
  return 0;
}

TEST(ShieldReport, VerdictLineCountsAgreeWithTheJsonLists) {
  const ShieldResult r = sample();
  const auto [first, last] = verdictLines(r);
  EXPECT_EQ(first, last);
  EXPECT_EQ(first,
            "Shield: silver, 2 trusted functions, 1 trusted field, 1 declared effect, 2 trusted contracts, 2 library "
            "functions, assuming libstdc++ 16, glibc 2.44");
  const auto o = json(r);
  const auto* trusted = o.getObject("trusted");
  ASSERT_NE(trusted, nullptr);
  EXPECT_EQ(countOf(first, "trusted function"), trusted->getArray("functions")->size());
  EXPECT_EQ(countOf(first, "trusted field"), trusted->getArray("fields")->size());
  EXPECT_EQ(countOf(first, "declared effect"), trusted->getArray("effects")->size());
  EXPECT_EQ(countOf(first, "trusted contract"), trusted->getArray("contracts")->size());
  EXPECT_EQ(countOf(first, "library function"), o.getObject("std")->getArray("functions")->size());
  EXPECT_EQ(*o.getString("level"), "silver");
}

TEST(ShieldReport, TheReceiptNamesWhatTheVerdictLineCounts) {
  const ShieldResult r = sample();
  const ReceiptShield s = receiptShield(r);
  const auto [first, last] = verdictLines(r);
  EXPECT_EQ(s.level, "silver");
  EXPECT_EQ(countOf(first, "trusted function"), s.trustedFunctions.size());
  EXPECT_EQ(countOf(first, "trusted field"), s.trustedFields.size());
  EXPECT_EQ(countOf(first, "declared effect"), s.effects.size());
  EXPECT_EQ(countOf(first, "trusted contract"), s.trustedContracts.size());
  EXPECT_EQ(countOf(first, "library function"), s.libraryFunctions.size());
  EXPECT_EQ(s.standardLibrary, "libstdc++ 16, glibc 2.44");
}

TEST(ShieldReport, WithoutALevelTheVerdictLineCountsNothing) {
  ShieldResult r = sample();
  r.level.reset();
  const auto [first, last] = verdictLines(r);
  EXPECT_EQ(first, "Shield: unavailable");
  EXPECT_EQ(last, first);
  EXPECT_TRUE(json(r).get("level")->getAsNull().has_value());
}

TEST(ShieldReport, ACountedContractWithoutAFileHasNoHash) {
  const auto o = json(sample());
  const auto* contracts = o.getObject("trusted")->getArray("contracts");
  ASSERT_EQ(contracts->size(), 2u);
  EXPECT_EQ(*(*contracts)[0].getAsObject()->getString("sha256"), "0123");
  EXPECT_EQ(*(*contracts)[1].getAsObject()->getString("file"), "");
  EXPECT_TRUE((*contracts)[1].getAsObject()->get("sha256")->getAsNull().has_value());
}

// SHD-18: a row with a proved declared exit shows its clause, and the
// report lists such rows; an interface row says what the client must do.
TEST(ShieldReport, ProvedDeclaredExitsHaveAClauseAndAListOfTheirOwn) {
  ShieldResult r;
  r.artifact = "abc";
  r.complete = true;
  r.level = Level::silver;
  r.library = true;
  ShieldResult::Row count;
  count.name = "count";
  count.usr = "c:@F@count#I#";
  count.object = "unit1.o";
  count.status = "silver";
  count.interface = true;
  count.exitType = "std::runtime_error";
  count.exitGuard = "n < 0";
  ShieldResult::Row plain;
  plain.name = "plain";
  plain.object = "unit1.o";
  plain.status = "silver";
  r.rows = {count, plain};
  std::ostringstream text;
  writeText(text, r, /*color=*/false);
  const std::string s = text.str();
  EXPECT_TRUE(s.contains("  unit1.o count: silver (throws std::runtime_error if n < 0) (interface)\n")) << s;
  EXPECT_TRUE(s.contains("  unit1.o plain: silver\n")) << s;
  EXPECT_TRUE(s.contains("declared exits:\n  count: throws std::runtime_error if n < 0\n    interface: the client's "
                         "call must handle or propagate it unless it proves the guard false (SLV-246)\n"))
      << s;
  const auto o = json(r);
  const auto* functions = o.getArray("functions");
  ASSERT_NE(functions, nullptr);
  const auto* exit = (*functions)[0].getAsObject()->getObject("exit");
  ASSERT_NE(exit, nullptr);
  EXPECT_EQ(exit->getString("type"), "std::runtime_error");
  EXPECT_EQ(exit->getString("guard"), "n < 0");
  EXPECT_EQ((*functions)[1].getAsObject()->getObject("exit"), nullptr);
  const auto* exits = o.getArray("declared_exits");
  ASSERT_NE(exits, nullptr);
  ASSERT_EQ(exits->size(), 1u);
  EXPECT_EQ((*exits)[0].getAsObject()->getString("name"), "count");
  EXPECT_EQ((*exits)[0].getAsObject()->getBoolean("interface"), true);
  // Without such a row, no list in the text and an empty one in JSON.
  r.rows = {plain};
  std::ostringstream none;
  writeText(none, r, /*color=*/false);
  EXPECT_FALSE(none.str().contains("declared exits:"));
  EXPECT_EQ(json(r).getArray("declared_exits")->size(), 0u);
}

}  // namespace
}  // namespace pork::shield
