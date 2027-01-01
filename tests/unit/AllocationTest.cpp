// STN-270, STN-271: the answer over the call graph, and the list of
// library functions that allocate nothing.
#include <gtest/gtest.h>

#include "Allocation.hpp"
#include "Receipt.hpp"
#include "StdAlloc.hpp"

namespace pork {
namespace {

AllocEvent own(std::string what, unsigned line) {
  AllocEvent e;
  e.kind = AllocEvent::Kind::own;
  e.what = std::move(what);
  e.file = "a.cpp";
  e.line = line;
  return e;
}

AllocEvent call(std::string usr, unsigned line, AllocEvent::Kind kind = AllocEvent::Kind::call) {
  AllocEvent e;
  e.kind = kind;
  e.what = usr;
  e.usr = std::move(usr);
  e.file = "a.cpp";
  e.line = line;
  return e;
}

// The answer as text: "" for nothing.
std::string text(const AllocAnswer& a) { return a.first ? allocationText(*a.first) : ""; }

FunctionFacts function(std::string usr, std::vector<AllocEvent> events) {
  FunctionFacts f;
  f.usr = usr;
  f.name = usr;
  f.allocEvents = std::move(events);
  return f;
}

TEST(Allocation, NothingWithoutEvents) {
  FactsMap facts{{"f", function("f", {})}};
  EXPECT_EQ(text(allocationAnswers(facts).at("f")), "");
}

TEST(Allocation, OwnEventNamesWhereAndWhichFunction) {
  FactsMap facts{{"f", function("f", {own("new int", 3)})}};
  EXPECT_EQ(text(allocationAnswers(facts).at("f")), "new int at a.cpp:3 (in f)");
}

TEST(Allocation, CalleeAnswerCounts) {
  FactsMap facts{{"f", function("f", {call("g", 2)})}, {"g", function("g", {own("throw", 9)})}};
  EXPECT_EQ(text(allocationAnswers(facts).at("f")), "throw at a.cpp:9 (in g)");
}

TEST(Allocation, FirstInSourceOrderFollowedIntoCallees) {
  FactsMap facts{{"f", function("f", {call("g", 2), own("new int", 3)})},
                 {"g", function("g", {own("throw", 9)})}};
  EXPECT_EQ(text(allocationAnswers(facts).at("f")), "throw at a.cpp:9 (in g)");
}

TEST(Allocation, RecursionThatAllocatesNothing) {
  FactsMap facts{{"f", function("f", {call("g", 2)})}, {"g", function("g", {call("f", 5)})}};
  auto a = allocationAnswers(facts);
  EXPECT_EQ(text(a.at("f")), "");
  EXPECT_EQ(text(a.at("g")), "");
}

TEST(Allocation, RecursionThatAllocates) {
  FactsMap facts{{"f", function("f", {call("g", 2)})}, {"g", function("g", {call("f", 5), own("throw", 6)})}};
  auto a = allocationAnswers(facts);
  EXPECT_EQ(text(a.at("f")), "throw at a.cpp:6 (in g)");
  EXPECT_EQ(text(a.at("g")), "throw at a.cpp:6 (in g)");
}

TEST(Allocation, CallWithoutFactsIsNotAnalysed) {
  FactsMap facts{{"f", function("f", {call("h", 4)})}};
  EXPECT_EQ(text(allocationAnswers(facts).at("f")), "h at a.cpp:4 (not analysed, in f)");
}

TEST(Allocation, TrustedCalleeAllocatesUnlessMarked) {
  FunctionFacts t = function("t", {});
  t.trusted = true;
  FunctionFacts q = function("q", {});
  q.trusted = true;
  q.noAlloc = true;
  FactsMap facts{{"f", function("f", {call("t", 4)})}, {"g", function("g", {call("q", 4)})}, {"t", t}, {"q", q}};
  auto a = allocationAnswers(facts);
  EXPECT_EQ(text(a.at("f")), "t at a.cpp:4 (trusted, in f)");
  EXPECT_EQ(text(a.at("g")), "");
}

TEST(Allocation, BelievedMarksAreAssumptions) {
  FunctionFacts q = function("q", {});
  q.trusted = true;
  q.noAlloc = true;
  AllocEvent assumed = own("r", 5);
  assumed.kind = AllocEvent::Kind::assumed;
  FactsMap facts{{"f", function("f", {call("q", 4), call("g", 6)})}, {"g", function("g", {assumed})}, {"q", q}};
  auto a = allocationAnswers(facts);
  EXPECT_EQ(text(a.at("f")), "");
  EXPECT_EQ(a.at("f").assumed, (std::set<std::string>{"no allocation in q", "no allocation in r"}));
  // An answer that allocates names no assumption.
  facts.at("g").allocEvents.push_back(own("throw", 7));
  EXPECT_TRUE(allocationAnswers(facts).at("f").assumed.empty());
}

TEST(Allocation, ClosedDispatchFollowsEveryOverride) {
  FunctionFacts base = function("B::get", {});
  FunctionFacts quiet = function("Q::get", {});
  quiet.overrides = {"B::get"};
  FunctionFacts loud = function("L::get", {own("throw", 7)});
  loud.overrides = {"B::get"};
  FactsMap facts{{"f", function("f", {call("B::get", 2, AllocEvent::Kind::closed)})},
                 {"B::get", base},
                 {"Q::get", quiet},
                 {"L::get", loud}};
  EXPECT_EQ(text(allocationAnswers(facts).at("f")), "throw at a.cpp:7 (in L::get)");
  facts.erase("L::get");
  EXPECT_EQ(text(allocationAnswers(facts).at("f")), "");
}

TEST(Allocation, ImplicitIsMarked) {
  AllocEvent e = own("std::basic_string::basic_string", 3);
  e.implicit = true;
  FactsMap facts{{"f", function("f", {e})}};
  EXPECT_EQ(text(allocationAnswers(facts).at("f")), "std::basic_string::basic_string at a.cpp:3 (implicit, in f)");
}

TEST(StdAlloc, ParsesEveryKindOfLine) {
  StdAllocList l = parseStdAlloc(
      "# comment\n"
      "class span [views.span]\n"
      "member vector::size [vector.capacity]\n"
      "member vector::vector(0) [vector.cons]\n"
      "member vector::vector(move) [vector.cons]\n"
      "member vector::clear [sequence.reqmts] destroys\n"
      "function min [alg.min.max] scalars\n"
      "function sort [alg.sort] elements\n"
      "member optional::value_or [optional.observe] elements\n"
      "function operator== [string.cmp] on basic_string,basic_string_view\n"
      "function operator== [iterators.common] on __gnu_cxx::__normal_iterator\n"
      "erased function [func.wrap.func]\n");
  EXPECT_TRUE(l.problems.empty());
  EXPECT_NE(l.member("std::span", "anything", 2, false), nullptr);
  EXPECT_NE(l.member("std::vector", "size", 0, false), nullptr);
  EXPECT_NE(l.member("std::vector", "vector", 0, true), nullptr);
  EXPECT_EQ(l.member("std::vector", "vector", 1, true), nullptr);
  // (move) answers only for a move constructor or move assignment.
  EXPECT_NE(l.member("std::vector", "vector", 1, true, true), nullptr);
  EXPECT_EQ(l.member("std::vector", "operator=", 1, false, true), nullptr);
  EXPECT_EQ(l.member("std::vector", "push_back", 1, false), nullptr);
  EXPECT_TRUE(l.member("std::vector", "clear", 0, false)->destroys);
  ASSERT_EQ(l.function("std::min").size(), 1u);
  EXPECT_TRUE(l.function("std::min")[0]->scalars);
  EXPECT_TRUE(l.function("std::sort")[0]->elements);
  EXPECT_FALSE(l.function("std::sort")[0]->scalars);
  EXPECT_TRUE(l.member("std::optional", "value_or", 1, false)->elements);
  EXPECT_EQ(l.function("std::operator==").size(), 2u);
  EXPECT_TRUE(l.function("std::ranges::min").empty());
  EXPECT_TRUE(l.erased.contains("std::function"));
}

TEST(StdAlloc, RejectsWhatDoesNotParse) {
  StdAllocList l = parseStdAlloc("member vector::size\nbogus x [a]\nfunction f [s] sometimes\n");
  EXPECT_EQ(l.problems.size(), 3u);
}

TEST(StdAlloc, BuiltInListParses) {
  EXPECT_TRUE(stdAllocList().problems.empty());
  EXPECT_FALSE(stdAllocList().members.empty());
}


constexpr char kReceiptHead[] = "pork-receipt 2\nlibrary a.a sha256 00\n";

TEST(AllocationReceipt, ReadsAllocatesNothingOnce) {
  auto r = parseReceipt(std::string(kReceiptHead) + "function u\n  name f\n  level stone\n  allocates nothing\n");
  ASSERT_TRUE(r.has_value()) << r.error();
  EXPECT_TRUE(r->entries.at("u").allocatesNothing);
  auto without = parseReceipt(std::string(kReceiptHead) + "function u\n  name f\n  level stone\n");
  ASSERT_TRUE(without.has_value()) << without.error();
  EXPECT_FALSE(without->entries.at("u").allocatesNothing);
  EXPECT_FALSE(parseReceipt(std::string(kReceiptHead) + "function u\n  name f\n  level stone\n  allocates some\n"));
  EXPECT_FALSE(parseReceipt(std::string(kReceiptHead) +
                            "function u\n  name f\n  level stone\n  allocates nothing\n  allocates nothing\n"));
}

TEST(AllocationReceipt, ACalleeTheReceiptClearsAllocatesNothing) {
  auto r = parseReceipt(std::string(kReceiptHead) +
                        "function q\n  name q\n  level stone\n  allocates nothing\n"
                        "function n\n  name n\n  level stone\n");
  ASSERT_TRUE(r.has_value()) << r.error();
  Receipts receipts;
  receipts.all.push_back(*r);
  FactsMap facts{{"f", function("f", {call("q", 2)})}, {"g", function("g", {call("n", 3)})}};
  auto a = allocationAnswers(facts, &receipts);
  EXPECT_EQ(text(a.at("f")), "");
  EXPECT_EQ(text(a.at("g")), "n at a.cpp:3 (the receipt does not say it allocates nothing, in g)");
}

}  // namespace
}  // namespace pork
