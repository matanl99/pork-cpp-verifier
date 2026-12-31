#include "Classify.hpp"
#include "Assumptions.hpp"
#include "Reasons.hpp"
#include "Receipt.hpp"

#include <gtest/gtest.h>

using pork::Callee;
using pork::FactsMap;
using pork::FunctionFacts;
using pork::Receipt;
using pork::Receipts;
using pork::TrustList;
using pork::Verdict;

namespace {

constexpr const char* kText =
    "pork-receipt 2\n"
    "pork 9.9.9\n"
    "library libx.a sha256 00ff\n"
    "function usr:lib_ok\n"
    "  name x::ok\n"
    "  signature int (int)\n"
    "  level stone\n"
    "  assuming type std::vector\n"
    "function usr:lib_bad\n"
    "  name x::bad\n"
    "  signature int ()\n"
    "  level not-stone\n"
    "  reason uses variable 'g' with static storage\n"
    "function usr:lib_send\n"
    "  name x::send\n"
    "  signature void (x::Sink &)\n"
    "  level stone\n"
    "  assuming dispatch x::Sink::put\n"
    "  dispatch usr:put\n";

Receipt parsed() {
  auto r = pork::parseReceipt(kText);
  EXPECT_TRUE(r.has_value()) << (r ? "" : r.error());
  return r ? *r : Receipt{};
}

FunctionFacts caller(const std::string& name, const std::string& callee) {
  FunctionFacts f;
  f.usr = "usr:" + name;
  f.name = name;
  f.callees.emplace("usr:" + callee, Callee{callee, callee, false});
  return f;
}

std::map<std::string, Verdict> run(std::initializer_list<FunctionFacts> fs, const Receipts& receipts,
                                   TrustList trust = {}) {
  FactsMap facts;
  for (const auto& f : fs) facts.emplace(f.usr, f);
  trust.receipts = &receipts;
  return classify(facts, trust);
}

}  // namespace

TEST(Receipt, ParsesTheFunctions) {
  Receipt r = parsed();
  EXPECT_EQ(r.porkVersion, "9.9.9");
  EXPECT_EQ(r.library, "libx.a");
  EXPECT_EQ(r.sha256, "00ff");
  ASSERT_EQ(r.entries.size(), 3u);
  EXPECT_EQ(r.entries.at("usr:lib_ok").name, "x::ok");
  EXPECT_EQ(r.entries.at("usr:lib_ok").assumptions, pork::Assumptions{"type std::vector"});
  EXPECT_EQ(r.entries.at("usr:lib_bad").reason, "uses variable 'g' with static storage");
  EXPECT_EQ(r.entries.at("usr:lib_send").dispatches, std::set<std::string>{"usr:put"});
}

TEST(Receipt, RejectsWhatItDoesNotKnow) {
  EXPECT_FALSE(pork::parseReceipt("").has_value());
  EXPECT_FALSE(pork::parseReceipt("pork-receipt 2\n").has_value());  // no library line
  // An older format, or a file without a format line, says what to do.
  auto older = pork::parseReceipt("pork-receipt 1\npork 1\nlibrary a.a sha256 00\n");
  ASSERT_FALSE(older.has_value());
  EXPECT_EQ(older.error(), "a receipt of format 1, this pork reads format 2: regenerate the receipt with this pork");
  auto unversioned = pork::parseReceipt("pork 1\nlibrary a.a sha256 00\n");
  ASSERT_FALSE(unversioned.has_value());
  EXPECT_EQ(unversioned.error(), "line 1: no receipt format line (expected 'pork-receipt 2'): not a receipt, or one "
                                 "older than its format; regenerate it with this pork: 'pork 1'");
  // A function line has one level, parsed once; gold and diamond are levels.
  auto gold = pork::parseReceipt("pork-receipt 2\nlibrary a.a sha256 00\nfunction u\n  name f\n  level gold\n");
  ASSERT_TRUE(gold.has_value()) << gold.error();
  EXPECT_EQ(gold->entries.at("u").level, pork::LevelName::gold);
  EXPECT_TRUE(gold->entries.at("u").provedSilver());
  EXPECT_FALSE(pork::parseReceipt("pork-receipt 2\nlibrary a.a sha256 00\nfunction u\n  name f\n  level stone\n"
                                  "  level gold\n")
                   .has_value());
  EXPECT_FALSE(pork::parseReceipt("pork-receipt 2\nlibrary a.a sha256 00\nfunction u\n  name f\n").has_value());
  auto diamond = pork::parseReceipt("pork-receipt 2\nlibrary a.a sha256 00\nfunction u\n  name f\n  level diamond\n");
  ASSERT_TRUE(diamond.has_value()) << diamond.error();
  EXPECT_EQ(diamond->entries.at("u").level, pork::LevelName::diamond);
  EXPECT_TRUE(diamond->entries.at("u").provedSilver());
  EXPECT_FALSE(pork::parseReceipt("pork-receipt 2\npork 1\n").has_value());  // no library line
  EXPECT_FALSE(pork::parseReceipt("pork-receipt 2\nlibrary a.a sha256 00\nfunction u\n  name f\n  level maybe\n")
                   .has_value());
  EXPECT_FALSE(pork::parseReceipt("pork-receipt 2\nlibrary a.a sha256 00\n  level stone\n").has_value());
  EXPECT_FALSE(
      pork::parseReceipt("pork-receipt 2\nlibrary a.a sha256 00\nfunction u\n  name f\n  level stone\n  colour red\n")
          .has_value());
}

// DIA-8: a function Silver via PORK_EQUIVALENT keeps its level only when
// its reference is a Silver function of the same receipt; otherwise it is
// Stone there, without a contract for its callers' proofs.
TEST(Receipt, SilverViaNeedsItsReferenceSilverInTheReceipt) {
  const std::string head = "pork-receipt 2\nlibrary a.a sha256 00\n";
  const std::string impl = "function i\n  name fast\n  level silver\n  via r\n  c int fast(void);\n";
  auto both = pork::parseReceipt(head + impl + "function r\n  name ref\n  level silver\n");
  ASSERT_TRUE(both.has_value()) << both.error();
  EXPECT_TRUE(both->entries.at("i").provedSilver());
  EXPECT_EQ(both->entries.at("i").via, "r");
  EXPECT_FALSE(both->entries.at("i").contract.empty());
  auto stoneRef = pork::parseReceipt(head + impl + "function r\n  name ref\n  level stone\n");
  ASSERT_TRUE(stoneRef.has_value()) << stoneRef.error();
  EXPECT_EQ(stoneRef->entries.at("i").level, pork::LevelName::stone);
  EXPECT_TRUE(stoneRef->entries.at("i").contract.empty());
  auto missing = pork::parseReceipt(head + impl);
  ASSERT_TRUE(missing.has_value()) << missing.error();
  EXPECT_EQ(missing->entries.at("i").level, pork::LevelName::stone);
  EXPECT_FALSE(pork::parseReceipt(head + impl + "  via r\n").has_value());  // two via lines
  // The writer warns about the last case (pork's --receipt-out).
  using Pairs = std::vector<std::pair<std::string, std::string>>;
  EXPECT_EQ(pork::receiptViaNotExported(head + impl), (Pairs{{"i", "r"}}));
  EXPECT_TRUE(pork::receiptViaNotExported(head + impl + "function r\n  name ref\n  level silver\n").empty());
  EXPECT_TRUE(pork::receiptViaNotExported(head + "function r\n  name ref\n  level silver\n").empty());
  EXPECT_TRUE(pork::receiptViaNotExported("not a receipt").empty());
}

// SHD-11: the Shield line of a product's receipt, checked against the
// function lines when the receipt is read.
TEST(Receipt, TheShieldLineAgreesWithTheFunctions) {
  const std::string head = "pork-receipt 2\nlibrary libx.a sha256 00ff\n";
  const std::string functions =
      "function usr:get\n  name x::get\n  signature int ()\n  level silver\n"
      "function usr:raw\n  name x::raw\n  signature int ()\n  level trusted\n";
  pork::ReceiptShield shield{.level = "stone", .trustedFunctions = {"x::raw"}, .libraryFunctions = {"strlen"},
                             .effects = {{"x::raw", "reads its arguments"}}, .standardLibrary = "glibc 2.44",
                             .compilerSupport = {"__divti3", "memcpy"}};
  const std::string lines = pork::receiptShieldLines(shield);
  auto r = pork::parseReceipt(head + lines + functions);
  ASSERT_TRUE(r.has_value()) << r.error();
  ASSERT_TRUE(r->shield.has_value());
  EXPECT_EQ(r->shield->level, "stone");
  EXPECT_EQ(r->shield->trustedFunctions, std::vector<std::string>{"x::raw"});
  EXPECT_EQ(r->shield->effects.at(0).second, "reads its arguments");
  EXPECT_EQ(r->shield->standardLibrary, "glibc 2.44");
  EXPECT_EQ(r->shield->compilerSupport, (std::vector<std::string>{"__divti3", "memcpy"}));
  EXPECT_EQ(r->shield->counts.at("library-functions"), 1u);
  // Without the line the receipt says nothing about Shield.
  r = pork::parseReceipt(head + functions);
  ASSERT_TRUE(r.has_value()) << r.error();
  EXPECT_FALSE(r->shield.has_value());
  auto refused = [&](const std::string& text, const std::string& why) {
    auto bad = pork::parseReceipt(text);
    ASSERT_FALSE(bad.has_value()) << text;
    EXPECT_NE(bad.error().find(why), std::string::npos) << bad.error();
  };
  // A level above a function's: the product's level is the lowest.
  shield.level = "silver";
  refused(head + pork::receiptShieldLines(shield) + functions + "function usr:low\n  name x::low\n  level stone\n",
          "x::low is stone, below the product's level silver");
  shield.level = "gold";
  // Gold over Silver lines: the lines bound the level, so it is refused.
  refused(head + pork::receiptShieldLines(shield) + functions, "x::get is silver, below the product's level gold");
  // Gold over Gold lines agrees.
  std::string golden = functions;
  golden.replace(golden.find("level silver"), 12, "level gold");
  EXPECT_TRUE(pork::parseReceipt(head + pork::receiptShieldLines(shield) + golden).has_value());
  // Diamond over Gold or Silver lines is refused, over Diamond lines agrees.
  shield.level = "diamond";
  refused(head + pork::receiptShieldLines(shield) + golden, "x::get is gold, below the product's level diamond");
  refused(head + pork::receiptShieldLines(shield) + functions, "x::get is silver, below the product's level diamond");
  std::string diamonds = functions;
  diamonds.replace(diamonds.find("level silver"), 12, "level diamond");
  EXPECT_TRUE(pork::parseReceipt(head + pork::receiptShieldLines(shield) + diamonds).has_value());
  shield.level = "stone";
  // A count that differs from the names, a trusted function it does not
  // name, a not-stone function, an unknown level.
  std::string text = head + pork::receiptShieldLines(shield) + functions;
  refused(std::string(text).replace(text.find("trusted-functions 1"), 19, "trusted-functions 2"),
          "trusted-functions 2, but 1 named");
  shield.trustedFunctions.clear();
  refused(head + pork::receiptShieldLines(shield) + functions, "x::raw is trusted, but the shield line does not name it");
  shield.trustedFunctions = {"x::raw"};
  refused(head + pork::receiptShieldLines(shield) + functions + "function usr:bad\n  name x::bad\n  level not-stone\n",
          "x::bad is not-stone");
  shield.level = "trusted";
  refused(head + pork::receiptShieldLines(shield) + functions, "unknown level 'trusted'");
  refused(head + "shield-trusted-function x::raw\n" + functions, "a shield fact before the shield line");
}

TEST(Receipt, StoneFunctionIsAcceptedWithTheReceiptAsAssumption) {
  Receipts receipts{{parsed()}};
  TrustList trust;
  trust.types.insert("std::vector");
  Verdict v = run({caller("a", "lib_ok")}, receipts, trust).at("usr:a");
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_EQ(v.assumptions, (pork::Assumptions{"receipt libx.a", "type std::vector"}));
}

TEST(Receipt, DoesNotWidenTheTrustOfTheRun) {
  Receipts receipts{{parsed()}};
  Verdict v = run({caller("a", "lib_ok")}, receipts).at("usr:a");
  EXPECT_EQ(v, Verdict::notStone("calls 'lib_ok', whose receipt from libx.a assumes 'type std::vector', which is not "
                                 "trusted here (STN-228)"));
}

// STN-228, STN-258: a trusted function's declared claim does not hide its
// name from the check: the name shall be trusted here, with or without it.
TEST(Receipt, ADeclaredClaimIsCheckedByTheName) {
  auto r = pork::parseReceipt(
      "pork-receipt 2\npork 9.9.9\nlibrary libx.a sha256 00ff\n"
      "function usr:lib_report\n  name x::report\n  signature int ()\n  level stone\n"
      "  assuming Channel::send\t\treads its arguments, keeps no loan\n");
  ASSERT_TRUE(r.has_value()) << r.error();
  Receipts receipts{{*r}};
  Verdict v = run({caller("a", "lib_report")}, receipts).at("usr:a");
  EXPECT_EQ(v, Verdict::notStone("calls 'lib_report', whose receipt from libx.a assumes 'Channel::send', which is not "
                                 "trusted here (STN-228)"));
  TrustList trust;
  trust.names.insert("Channel::send");
  Verdict ok = run({caller("a", "lib_report")}, receipts, trust).at("usr:a");
  EXPECT_EQ(ok.kind, Verdict::Kind::stone);
  EXPECT_TRUE(ok.assumptions.contains(pork::Assumption("Channel::send", "", "reads its arguments, keeps no loan")));
}

// STN-228, STN-257: a trusted field the library's function relies on is
// trusted here too, by a line naming it, or the call is rejected.
TEST(Receipt, ATrustedFieldIsTrustedHereToo) {
  auto r = pork::parseReceipt(
      "pork-receipt 2\npork 9.9.9\nlibrary libx.a sha256 00ff\n"
      "function usr:lib_send\n  name x::send\n  signature int ()\n  level stone\n"
      "  assuming trusted field chan::Channel::h_\n");
  ASSERT_TRUE(r.has_value()) << r.error();
  Receipts receipts{{*r}};
  Verdict v = run({caller("a", "lib_send")}, receipts).at("usr:a");
  EXPECT_EQ(v, Verdict::notStone("calls 'lib_send', whose receipt from libx.a assumes 'trusted field "
                                 "chan::Channel::h_', which is not trusted here (STN-228)"));
  for (const char* line : {"chan::Channel::h_", "chan::*"}) {
    TrustList trust;
    trust.names.insert(line);
    EXPECT_EQ(run({caller("a", "lib_send")}, receipts, trust).at("usr:a").kind, Verdict::Kind::stone) << line;
  }
  TrustList other;
  other.names.insert("chan::Channel::send");
  EXPECT_EQ(run({caller("a", "lib_send")}, receipts, other).at("usr:a").kind, Verdict::Kind::notStone);
}

TEST(Receipt, NotStoneFunctionIsAReasonEvenWhenTrusted) {
  Receipts receipts{{parsed()}};
  TrustList trust;
  trust.names.insert("x::*");
  trust.names.insert("lib_bad");
  Verdict v = run({caller("a", "lib_bad")}, receipts, trust).at("usr:a");
  EXPECT_EQ(v, Verdict::notStone("calls 'lib_bad', which the receipt of libx.a gives not-stone (uses variable 'g' "
                                 "with static storage) (STN-228)"));
}

TEST(Receipt, OverrideThatIsNotStoneRejectsTheCall) {
  Receipts receipts{{parsed()}};
  FunctionFacts impl;
  impl.usr = "usr:Log::put";
  impl.name = "Log::put";
  impl.local = "uses a global";
  impl.overrides.insert("usr:put");
  Verdict v = run({caller("a", "lib_send"), impl}, receipts).at("usr:a");
  EXPECT_EQ(v, Verdict::notStone("calls 'lib_send' of libx.a, which may call 'Log::put', not stone (STN-228)"));
}

TEST(Receipt, StoneOverrideAddsItsAssumptions) {
  Receipts receipts{{parsed()}};
  FunctionFacts impl;
  impl.usr = "usr:Log::put";
  impl.name = "Log::put";
  impl.overrides.insert("usr:put");
  impl.callees.emplace("usr:std::abs", Callee{"std::abs", "std::abs", false});
  TrustList trust;
  trust.names.insert("std::abs");
  Verdict v = run({caller("a", "lib_send"), impl}, receipts, trust).at("usr:a");
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_EQ(v.assumptions, (pork::Assumptions{"dispatch x::Sink::put", "receipt libx.a", "std::abs"}));
}

TEST(Receipt, BoundedGoldWithSupplementarySilverKeepsItsOwnEvidence) {
  FunctionFacts f = caller("fast", "std::abs");
  f.exported = true;
  f.signature = "unsigned (std::span<const unsigned>)";
  auto v = Verdict::stone();
  v.kind = Verdict::Kind::silver;
  v.gold.status = pork::GoldResult::Status::proved;
  v.sizeBound = 16;
  v.assumptions = {"std::span size <= 16"};
  v.silverVia = "mask";
  auto text = pork::writeReceipt({{f.usr, f}}, {{f.usr, v}}, {}, Receipts{}, "1.0", "liba.a", "ab", {},
                                 [](const FunctionFacts&) { return true; }, {}, pork::LevelName::gold);
  EXPECT_TRUE(text.contains("  level gold\n"));
  EXPECT_TRUE(text.contains("  assuming std::span size <= 16\n"));
  EXPECT_FALSE(text.contains("  via "));
}

TEST(Receipt, WritesTheExportedFunctions) {
  FactsMap facts;
  FunctionFacts ok = caller("ok", "std::abs");
  ok.exported = true;
  ok.signature = "int (int)";
  ok.receiptTypes["target"] = "test model";
  FunctionFacts inner = caller("inner", "std::abs");
  facts.emplace(ok.usr, ok);
  facts.emplace(inner.usr, inner);
  std::map<std::string, Verdict> v;
  v["usr:ok"] = Verdict::stone();
  v["usr:ok"].assumptions = {"std::abs"};
  v["usr:inner"] = Verdict::stone();
  std::string text = pork::writeReceipt(facts, v, {}, Receipts{}, "1.0", "liba.a", "ab", {}, [](const FunctionFacts&) { return true; });
  EXPECT_EQ(text,
            "pork-receipt 2\npork 1.0\nlibrary liba.a sha256 ab\n"
            "function usr:ok\n  name ok\n  signature int (int)\n  abi target\ttest model\n  level stone\n  assuming std::abs\n");
  auto back = pork::parseReceipt(text);
  ASSERT_TRUE(back.has_value());
  EXPECT_EQ(back->entries.size(), 1u);
  EXPECT_EQ(back->entries.at("usr:ok").receiptTypes, ok.receiptTypes);
  EXPECT_FALSE(pork::parseReceipt(text + "  abi target\tother\n").has_value());
  EXPECT_FALSE(pork::parseReceipt(text + "  abi missing-value\n").has_value());
}

// A function line says the level the run proves, as the report does: gold
// with --gold, diamond with --diamond, never more; a restricted proof says
// stone (`assuming proved for`).
TEST(Receipt, AFunctionLineSaysNoMoreThanTheRunProves) {
  FactsMap facts;
  FunctionFacts f = caller("f", "std::abs");
  f.exported = true;
  f.signature = "int (int)";
  facts.emplace(f.usr, f);
  std::map<std::string, Verdict> v;
  v["usr:f"] = Verdict::stone();
  v["usr:f"].kind = Verdict::Kind::silver;
  v["usr:f"].gold.status = pork::GoldResult::Status::proved;
  v["usr:f"].diamond.emplace().proved = true;
  auto level = [&](pork::LevelName top) {
    std::string text = pork::writeReceipt(facts, v, {}, Receipts{}, "1.0", "liba.a", "ab", {},
                                          [](const FunctionFacts&) { return true; }, {}, top);
    auto back = pork::parseReceipt(text);
    EXPECT_TRUE(back.has_value()) << text;
    return back ? back->entries.at("usr:f").level : pork::LevelName::notStone;
  };
  EXPECT_EQ(level(pork::LevelName::silver), pork::LevelName::silver);
  EXPECT_EQ(level(pork::LevelName::gold), pork::LevelName::gold);
  EXPECT_EQ(level(pork::LevelName::diamond), pork::LevelName::diamond);
  // An equivalence that held but a postcondition not proved: silver.
  v["usr:f"].gold = {};
  EXPECT_EQ(level(pork::LevelName::diamond), pork::LevelName::silver);
  // An equivalence that did not hold over the whole domain: gold.
  v["usr:f"].gold.status = pork::GoldResult::Status::proved;
  v["usr:f"].diamond->proved = false;
  EXPECT_EQ(level(pork::LevelName::diamond), pork::LevelName::gold);
  v["usr:f"].diamond->proved = true;
  v["usr:f"].provedFor = "x < 10";
  EXPECT_EQ(level(pork::LevelName::diamond), pork::LevelName::stone);
}

TEST(Receipt, CarriesTheFlow) {
  FactsMap facts;
  FunctionFacts split = caller("split", "std::abs");
  split.exported = true;
  split.signature = "void (int, int &, int &)";
  facts.emplace(split.usr, split);
  std::map<std::string, Verdict> v;
  v["usr:split"] = Verdict::stone();
  pork::FlowSummary flow;
  flow.known = true;
  flow.params = {"x", "hi", "lo"};
  flow.deps["hi"] = {"x"};
  flow.deps["lo"] = {"x"};
  flow.deps["return"] = {};
  flow.always = {"hi", "lo"};
  flow.mayThrow = true;
  std::map<std::string, pork::FlowSummary> flows{{"usr:split", flow}};
  std::string text =
      pork::writeReceipt(facts, v, flows, Receipts{}, "1.0", "liba.a", "ab", {}, [](const FunctionFacts&) { return true; });
  auto back = pork::parseReceipt(text);
  ASSERT_TRUE(back.has_value()) << back.error();
  ASSERT_TRUE(back->entries.at("usr:split").flow.has_value());
  EXPECT_EQ(*back->entries.at("usr:split").flow, flow);
  Receipts receipts{{*back}};
  EXPECT_EQ(receipts.flows().at("usr:split"), flow);
}

TEST(Receipt, RejectsAFlowFactWithoutTheFlowLine) {
  EXPECT_FALSE(pork::parseReceipt("pork-receipt 2\nlibrary a.a sha256 00\nfunction u\n  name f\n  level stone\n"
                                  "  flow-dep\treturn\tx\n")
                   .has_value());
}

TEST(Receipt, CarriesTheLoanSummaryAsWritten) {
  FactsMap facts;
  FunctionFacts f = caller("keep", "std::abs");
  f.exported = true;
  f.signature = "void (int &)";
  f.loanSummary = "7:loans-1 1:0 4:a b ";  // any text on one line, spaces kept
  facts.emplace(f.usr, f);
  std::map<std::string, Verdict> v{{"usr:keep", Verdict::stone()}};
  std::string text =
      pork::writeReceipt(facts, v, {}, Receipts{}, "1.0", "liba.a", "ab", {}, [](const FunctionFacts&) { return true; });
  auto back = pork::parseReceipt(text);
  ASSERT_TRUE(back.has_value()) << back.error();
  EXPECT_EQ(back->entries.at("usr:keep").loans, f.loanSummary);
  Receipts receipts{{*back}};
  EXPECT_EQ(receipts.loanSummaries().at("usr:keep"), *f.loanSummary);
  facts.at("usr:keep").loanSummary = "two\nlines";
  text = pork::writeReceipt(facts, v, {}, Receipts{}, "1.0", "liba.a", "ab", {}, [](const FunctionFacts&) { return true; });
  EXPECT_EQ(text.find("  loans"), std::string::npos);
}

TEST(Receipt, KeepsHeadersAndTheClassOfAnAssumption) {
  FactsMap facts;
  FunctionFacts f = caller("count", "std::abs");
  f.exported = true;
  f.signature = "int (int)";
  facts.emplace(f.usr, f);
  Verdict stone = Verdict::stone();
  stone.assumptions.insert(pork::Assumption("std::vector::size", "std::vector"));
  stone.assumptions.insert(pork::Assumption("Channel::send", "", "reads its arguments, keeps no loan"));
  std::map<std::string, Verdict> v{{"usr:count", stone}};
  std::string text = pork::writeReceipt(facts, v, {}, Receipts{}, "1.0", "liba.a", "ab",
                                        {{"include/a.hpp", "cd"}}, [](const FunctionFacts&) { return true; },
                                        {{"usr:inline", 17}});
  EXPECT_NE(text.find("\nheader include/a.hpp sha256 cd\n"), std::string::npos) << text;
  EXPECT_NE(text.find("  assuming std::vector::size\tstd::vector\n"), std::string::npos) << text;
  EXPECT_NE(text.find("  assuming Channel::send\t\treads its arguments, keeps no loan\n"), std::string::npos) << text;
  auto back = pork::parseReceipt(text);
  ASSERT_TRUE(back.has_value()) << back.error();
  ASSERT_EQ(back->headers.size(), 1u);
  EXPECT_EQ(back->headerBodies.at("usr:inline"), 17u);
  EXPECT_FALSE(pork::parseReceipt(text + "body 17 usr:inline\n"));
  EXPECT_FALSE(pork::parseReceipt("pork-receipt 2\nlibrary a.a sha256 ab\nheader a.hpp sha256 cd\n"));
  EXPECT_EQ(back->headers[0], (std::pair<std::string, std::string>{"include/a.hpp", "cd"}));
  EXPECT_EQ(back->entries.at("usr:count").assumptions, stone.assumptions);
}

TEST(Receipt, ReadsTheContractLineByLine) {
  auto r = pork::parseReceipt(
      "pork-receipt 2\npork 1.0\nlibrary liba.a sha256 ab\nfunction usr:q\n  name q\n  signature int (int)\n"
      "  level silver\n  c #include \"pork_contracts.h\"\n  c\n  c int q__int(int b)\n  c {\n"
      "  c   return b;\n  c }\nfunction usr:s\n  name s\n  signature int (int)\n  level stone\n"
      "  c int s__int(int b);\n");
  ASSERT_TRUE(r.has_value()) << r.error();
  EXPECT_EQ(r->entries.at("usr:q").contract,
            "#include \"pork_contracts.h\"\n\nint q__int(int b)\n{\n  return b;\n}\n");
  // only a silver function's contract is used
  Receipts receipts{{*r}};
  EXPECT_EQ(receipts.contracts(), std::vector<std::string>{r->entries.at("usr:q").contract});
}

TEST(Receipt, SaysWhyAFunctionOfItHasNoContract) {
  auto r = pork::parseReceipt(
      "pork-receipt 2\npork 1.0\nlibrary liba.a sha256 ab\nfunction usr:b\n  name lib::bump\n"
      "  signature int (int)\n  level stone\nfunction usr:d\n  name lib::step\n  signature int (int)\n"
      "  level silver\n");
  ASSERT_TRUE(r.has_value()) << r.error();
  Receipts receipts{{*r}};
  EXPECT_EQ(pork::explainReceiptContracts("no contract for 'lib::bump' (+1 more)", receipts),
            "calls 'lib::bump', which is stone but not silver in the receipt of liba.a (+1 more)");
  EXPECT_EQ(pork::explainReceiptContracts("no contract for 'lib::step'", receipts),
            "call to 'lib::step' (SLV-21): the receipt of liba.a records silver without a contract");
  // a function no receipt names keeps the reason of SLV-21
  EXPECT_EQ(pork::explainReceiptContracts("no contract for 'other'", receipts), "no contract for 'other'");
  EXPECT_EQ(pork::notSilverKind("calls 'lib::bump', which is stone but not silver in the receipt of liba.a"), "callee");
  EXPECT_EQ(pork::notSilverKind(pork::explainReceiptContracts("no contract for 'lib::step'", receipts)),
            "outside Silver");
}

TEST(Receipt, TellsOverloadsApartByTheUsrOfTheCall) {
  auto r = pork::parseReceipt(
      "pork-receipt 2\npork 1.0\nlibrary liba.a sha256 ab\nfunction usr:i\n  name scale\n"
      "  signature int (int)\n  level stone\nfunction usr:l\n  name scale\n  signature long (long)\n"
      "  level silver\n");
  ASSERT_TRUE(r.has_value()) << r.error();
  Receipts receipts{{*r}};
  EXPECT_EQ(pork::explainReceiptContracts("no contract for 'scale'", receipts, {{"scale", "usr:l"}}),
            "call to 'scale' (SLV-21): the receipt of liba.a records silver without a contract");
  EXPECT_EQ(pork::explainReceiptContracts("no contract for 'scale'", receipts, {{"scale", "usr:i"}}),
            "calls 'scale', which is stone but not silver in the receipt of liba.a");
  // without the usr (or with both overloads called), the name does not say
  EXPECT_EQ(pork::explainReceiptContracts("no contract for 'scale'", receipts), "no contract for 'scale'");
  EXPECT_EQ(pork::explainReceiptContracts("no contract for 'scale'", receipts, {{"scale", ""}}),
            "no contract for 'scale'");
}

// SLV-21: one contract per function over all receipts.
TEST(Receipt, TwoReceiptsWithOneContractNameClash) {
  auto receipt = [](std::string library, std::string usr, std::string name, std::string contract) {
    pork::Receipt r;
    r.library = std::move(library);
    pork::ReceiptEntry e;
    e.name = std::move(name);
    e.level = pork::LevelName::silver;
    e.contract = std::move(contract);
    r.entries.emplace(std::move(usr), std::move(e));
    return r;
  };
  const std::string three = "#define f_lib__half_1 lib__half__int\nint f_lib__half_1(int a) { return 3; }\n";
  const std::string five = "#define f_lib__half_1 lib__half__int\nint f_lib__half_1(int a) { return 5; }\n";
  // The same contract twice: one library reached two ways.
  EXPECT_EQ((pork::Receipts{{receipt("liba.a", "c:@F@half", "lib::half", three),
                       receipt("liba.a", "c:@F@half", "lib::half", three)}})
                .contractClash(),
            "");
  EXPECT_NE((pork::Receipts{{receipt("liba.a", "c:@F@half", "lib::half", three),
                       receipt("libb.a", "c:@F@half", "lib::half", five)}})
                .contractClash()
                .find("'lib::half' has different contracts in the receipts of liba.a and libb.a"),
            std::string::npos);
  // Two functions, one C name.
  EXPECT_NE((pork::Receipts{{receipt("liba.a", "c:@N@a@F@b__c", "a::b__c", three),
                       receipt("libb.a", "c:@N@a__b@F@c", "a__b::c", five)}})
                .contractClash()
                .find("have one C name, 'lib__half__int'"),
            std::string::npos);
  // One library analysed in two directories: only the #line paths differ.
  const std::string here = "#line 2 \"/a/src/half.cpp\"\n" + three;
  const std::string there = "#line 2 \"/b/src/half.cpp\"\n" + three;
  EXPECT_EQ((pork::Receipts{{receipt("liba.a", "c:@F@half", "lib::half", here),
                       receipt("liba.a", "c:@F@half", "lib::half", there)}})
                .contractClash(),
            "");
  // Anything else still counts, the #define line included.
  const std::string renamed = "#line 2 \"/b/src/half.cpp\"\n#define f_lib__half_1 lib__half2__int\n"
                              "int f_lib__half_1(int a) { return 3; }\n";
  EXPECT_NE((pork::Receipts{{receipt("liba.a", "c:@F@half", "lib::half", here),
                       receipt("liba.a", "c:@F@half", "lib::half", renamed)}})
                .contractClash()
                .find("has different contracts"),
            std::string::npos);
  EXPECT_NE((pork::Receipts{{receipt("liba.a", "c:@F@half", "lib::half", here),
                       receipt("libb.a", "c:@F@half", "lib::half", "#line 2 \"/b/src/half.cpp\"\n" + five)}})
                .contractClash()
                .find("has different contracts"),
            std::string::npos);
  // Not silver: no contract is used, no clash.
  pork::Receipt stone = receipt("libb.a", "c:@F@half", "lib::half", five);
  stone.entries.begin()->second.level = pork::LevelName::stone;
  EXPECT_EQ((pork::Receipts{{receipt("liba.a", "c:@F@half", "lib::half", three), stone}}).contractClash(), "");
}

// STN-228: a contract's `#line` paths are rewritten, in a receipt after
// `  c ` and in a contract at the line's start; other lines stay.
TEST(Receipt, MapsTheLinePathsOfAContract) {
  auto rel = [](const std::string& p) { return "../" + p.substr(p.rfind('/') + 1); };
  EXPECT_EQ(pork::mapLinePaths("function x\n  c #line 5 \"/tmp/a/src/geo.cpp\"\n  c int f(void);\n#line 1 \"/x.c\"\n",
                               "  c ", rel),
            "function x\n  c #line 5 \"../geo.cpp\"\n  c int f(void);\n#line 1 \"/x.c\"\n");
  EXPECT_EQ(pork::mapLinePaths("#line 5 \"../geo.cpp\"\nint f(void);", "",
                               [](const std::string& p) { return "/lib/" + p; }),
            "#line 5 \"/lib/../geo.cpp\"\nint f(void);");
  // A path with an escape is kept: it is not a plain file name.
  EXPECT_EQ(pork::mapLinePaths("#line 5 \"a\\\\b.c\"\n", "", rel), "#line 5 \"a\\\\b.c\"\n");
}

// SLV-249: a declared exit is exported as Stone without a contract, so no
// client relies on a normal-only receipt.
TEST(Receipt, DeclaredExitIsExportedAsStone) {
  FunctionFacts f = caller("count", "std::abs");
  f.exported = true;
  f.signature = "int (int)";
  f.declaresExit = true;
  auto v = Verdict::stone();
  v.kind = Verdict::Kind::silver;
  v.provedExitType = "std::runtime_error";
  v.provedExitGuard = "n < 0";
  v.assumptions = {"throws std::runtime_error"};
  auto text = pork::writeReceipt({{f.usr, f}}, {{f.usr, v}}, {}, Receipts{}, "1.0", "liba.a", "ab", {},
                                 [](const FunctionFacts&) { return true; });
  EXPECT_TRUE(text.contains("  level stone\n"));
  EXPECT_TRUE(text.contains("  assuming throws std::runtime_error\n"));
  EXPECT_FALSE(text.contains("  c "));
}

// SLV-249: a proved declared exit is exported with its exceptional
// contract only, led by its type and guard, and read back as one.
TEST(Receipt, ProvedDeclaredExitCarriesItsExceptionalContract) {
  FunctionFacts f = caller("count", "std::abs");
  f.exported = true;
  f.signature = "int (int)";
  f.declaresExit = true;
  pork::CFunction c;
  c.name = "f_count_1";
  c.exitType = "std::runtime_error";
  c.contract = "int f_count_1__exit(_Bool *pork_raised, int n)\n{\n  return n;\n}\n";
  f.c = c;
  auto v = Verdict::stone();
  v.kind = Verdict::Kind::silver;
  v.provedExitType = "std::runtime_error";
  v.provedExitGuard = "n < 0";
  v.assumptions = {"throws std::runtime_error"};
  auto text = pork::writeReceipt({{f.usr, f}}, {{f.usr, v}}, {}, Receipts{}, "1.0", "liba.a", "ab", {},
                                 [](const FunctionFacts&) { return true; });
  EXPECT_TRUE(text.contains("  level silver\n"));
  EXPECT_TRUE(text.contains("  throws-if std::runtime_error\tn < 0\n"));
  EXPECT_TRUE(text.contains("  c // pork throws-if std::runtime_error\tn < 0\n  c int f_count_1__exit("));
  EXPECT_TRUE(text.contains("  assuming throws std::runtime_error\n"));
  auto back = pork::parseReceipt(text);
  ASSERT_TRUE(back.has_value()) << back.error();
  Receipts receipts{{*back}};
  EXPECT_EQ(receipts.exits(), (std::map<std::string, std::string>{{f.usr, "std::runtime_error"}}));
  EXPECT_EQ(receipts.contracts().size(), 1u);
  // STN-244, STN-228: local ownership makes it not-stone in a receipt,
  // without the line or the exceptional contract.
  f.localOwnership = true;
  text = pork::writeReceipt({{f.usr, f}}, {{f.usr, v}}, {}, Receipts{}, "1.0", "liba.a", "ab", {},
                            [](const FunctionFacts&) { return true; });
  EXPECT_TRUE(text.contains("  level not-stone\n"));
  EXPECT_FALSE(text.contains("throws-if"));
  EXPECT_FALSE(text.contains("  c "));
  f.localOwnership = false;
  // SLV-249: a member function (here a const method of Counter) keeps the
  // Stone export, with its throws assumption, even when proved.
  f.record = "Counter";
  text = pork::writeReceipt({{f.usr, f}}, {{f.usr, v}}, {}, Receipts{}, "1.0", "liba.a", "ab", {},
                            [](const FunctionFacts&) { return true; });
  EXPECT_TRUE(text.contains("  level stone\n")) << text;
  EXPECT_FALSE(text.contains("throws-if"));
  EXPECT_FALSE(text.contains("  c "));
  EXPECT_TRUE(text.contains("  assuming throws std::runtime_error\n"));
  f.record.clear();
  // A guard that does not fit on one line: Stone, without a contract.
  v.provedExitGuard = "n <\n 0";
  text = pork::writeReceipt({{f.usr, f}}, {{f.usr, v}}, {}, Receipts{}, "1.0", "liba.a", "ab", {},
                            [](const FunctionFacts&) { return true; });
  EXPECT_TRUE(text.contains("  level stone\n"));
  EXPECT_FALSE(text.contains("throws-if"));
  EXPECT_FALSE(text.contains("  c "));
}

// SLV-249: the line and its exceptional contract come together, on a
// silver function; neither alone supplies a contract.
TEST(Receipt, ThrowsIfAndItsContractComeTogether) {
  const std::string head = "pork-receipt 2\npork 1.0\nlibrary liba.a sha256 ab\nfunction usr:c\n  name count\n"
                           "  signature int (int)\n";
  const std::string line = "  throws-if std::runtime_error\tn < 0\n";
  const std::string contract = "  c // pork throws-if std::runtime_error\tn < 0\n"
                               "  c int f_count_1__exit(_Bool *pork_raised, int n);\n";
  EXPECT_TRUE(pork::parseReceipt(head + "  level silver\n" + line + contract));
  auto missingLine = pork::parseReceipt(head + "  level silver\n" + contract);
  ASSERT_FALSE(missingLine);
  EXPECT_TRUE(missingLine.error().contains("an exceptional contract without its throws-if line (SLV-249)"));
  EXPECT_FALSE(pork::parseReceipt(head + "  level silver\n" + line));
  EXPECT_FALSE(pork::parseReceipt(head + "  level stone\n" + line + contract));
  // the line and the contract's own marker must agree
  EXPECT_FALSE(pork::parseReceipt(head + "  level silver\n  throws-if std::logic_error\tn < 0\n" + contract));
  EXPECT_FALSE(pork::parseReceipt(head + "  level silver\n" + line + line + contract));
}

// SLV-249: the type and the guard belong to the contract's identity, also
// when the C text of the contract is the same.
TEST(Receipt, ExitTypeOrGuardAloneMakesAnotherContract) {
  auto receipt = [](std::string library, std::string marker) {
    pork::Receipt r;
    r.library = std::move(library);
    pork::ReceiptEntry e;
    e.name = "count";
    e.level = pork::LevelName::silver;
    e.contract = std::string(pork::kExitContractMarker) + marker +
                 "\nint f_count_1__exit(_Bool *pork_raised, int n) { *pork_raised = 0; return n; }\n";
    r.entries.emplace("c:@F@count#I#", std::move(e));
    return r;
  };
  const auto base = receipt("liba.a", "std::runtime_error\tn < 0");
  EXPECT_EQ((Receipts{{base, receipt("liba.a", "std::runtime_error\tn < 0")}}).contractClash(), "");
  EXPECT_NE((Receipts{{base, receipt("libb.a", "std::range_error\tn < 0")}}).contractClash(), "");
  EXPECT_NE((Receipts{{base, receipt("libb.a", "std::runtime_error\tn < 1")}}).contractClash(), "");
}

// The limit only lowers: a rejected declaration stays not-stone, with its
// reason.
TEST(Receipt, RejectedDeclaredExitStaysNotStoneWithItsReason) {
  FunctionFacts f = caller("late", "std::abs");
  f.exported = true;
  f.signature = "int (int)";
  f.declaresExit = true;
  auto v = Verdict::notStone("PORK_THROWS_IF after a local declaration");
  auto text = pork::writeReceipt({{f.usr, f}}, {{f.usr, v}}, {}, Receipts{}, "1.0", "liba.a", "ab", {},
                                 [](const FunctionFacts&) { return true; });
  EXPECT_TRUE(text.contains("  level not-stone\n"));
  EXPECT_TRUE(text.contains("  reason PORK_THROWS_IF after a local declaration\n"));
}
