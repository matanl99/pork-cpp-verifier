#include "Silver.hpp"

#include "Reasons.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>

using pork::CFunction;
using pork::FactsMap;
using pork::FunctionFacts;
using pork::ProofFailure;
using pork::Verdict;

namespace {

class FakeProver : public pork::IProver {
 public:
  pork::ProofResult answer = std::vector<ProofFailure>{};
  std::vector<std::string> programs;
  std::string configuration() const override { return "fake"; }
  pork::ProofResult prove(const std::string& p) override {
    programs.push_back(p);
    return answer;
  }
};

// En funktion med en översättning där varje del bär funktionens namn.
FunctionFacts fn(const std::string& name, std::initializer_list<std::string> callees = {}) {
  FunctionFacts f;
  f.usr = "usr:" + name;
  f.name = name;
  for (const auto& c : callees) f.callees.emplace("usr:" + c, pork::Callee{c, c, false});
  CFunction c;
  c.name = "c_" + name;
  c.decls = {{"T", "<type T>"}, {"type:" + name, "<type " + name + ">"}};
  c.prototype = "<proto " + name + ">";
  c.definition = "<def " + name + ">";
  c.entry = "<entry " + name + ">";
  f.c = c;
  return f;
}

struct Fixture {
  std::map<std::string, Verdict> verdicts;
  FakeProver prover;
};

void run(Fixture& r, std::initializer_list<FunctionFacts> fs) {
  FactsMap facts;
  for (const auto& f : fs) {
    facts.emplace(f.usr, f);
    r.verdicts.emplace(f.usr, Verdict::stone());
  }
  pork::silver(facts, r.verdicts, r.prover);
}

}  // namespace

// --verdicts-out: each function's safety proof is reported once as it
// finishes, with its answer, before the verdicts are settled.
TEST(Silver, EachSafetyProofIsReportedOnceWithItsAnswer) {
  FactsMap facts;
  std::map<std::string, Verdict> verdicts;
  for (const auto& f : {fn("a"), fn("b", {"a"})}) {
    facts.emplace(f.usr, f);
    verdicts.emplace(f.usr, Verdict::stone());
  }
  FakeProver prover;
  prover.answer = std::vector<ProofFailure>{ProofFailure{"division by zero", "a.cpp", 3, {}}};
  std::mutex m;
  std::map<std::string, std::size_t> seen;
  std::size_t failed = 0;
  pork::silver(facts, verdicts, prover, 1, {}, {}, {}, {}, 0, false, nullptr, nullptr,
               [&](const FunctionFacts& f, const pork::ProofResult& answer) {
                 std::lock_guard lock(m);
                 ++seen[f.name];
                 if (answer && !answer->empty()) ++failed;
               });
  EXPECT_EQ(seen, (std::map<std::string, std::size_t>{{"a", 1}, {"b", 1}}));
  EXPECT_EQ(failed, 2u);
}

TEST(Silver, ProvedStoneFunctionBecomesSilver) {
  Fixture r;
  run(r, {fn("a")});
  EXPECT_EQ(r.verdicts.at("usr:a").kind, Verdict::Kind::silver);
  ASSERT_EQ(r.prover.programs.size(), 1u);
  EXPECT_EQ(r.prover.programs[0], "<type T><type a><proto a><def a><entry a>");
}

TEST(Silver, ProgramContainsCalleesTypesOnceAndOnlyRootEntry) {
  Fixture r;
  run(r, {fn("a", {"b"}), fn("b")});
  EXPECT_EQ(r.prover.programs[0],
            "<type T><type a><type b><proto a><proto b><def a><def b><entry a>");
}

TEST(Silver, FailureKeepsStoneWithReasonAndLocation) {
  Fixture r;
  r.prover.answer = std::vector<ProofFailure>{{"overflow in a + b", "/src/x.cpp", 7, ""},
                                              {"NaN", "/src/x.cpp", 8, ""}};
  run(r, {fn("a")});
  const Verdict& v = r.verdicts.at("usr:a");
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_EQ(v.reason, "overflow in a + b at x.cpp:7 (+1 more)");
}

// SLV-145: every finding is kept, with its place, in the prover's order;
// the loop counter and the unwinding assertion of the same bound are one.
TEST(Silver, EveryFindingIsKeptWithItsPlace) {
  Fixture r;
  r.prover.answer = std::vector<ProofFailure>{{"overflow in a + b", "/src/x.cpp", 7, ""},
                                              {pork::loopBoundFailure(4), "/src/x.cpp", 9, ""},
                                              {pork::loopBoundFailure(4), "/src/x.cpp", 9, ""},
                                              {"NaN", "/src/x.cpp", 8, ""}};
  run(r, {fn("a")});
  const Verdict& v = r.verdicts.at("usr:a");
  EXPECT_EQ(v.reason, "overflow in a + b at x.cpp:7 (+2 more)");
  EXPECT_EQ(v.findings, (std::vector<std::string>{"x.cpp:7: overflow in a + b",
                                                  "x.cpp:9: " + pork::loopBoundFailure(4), "x.cpp:8: NaN"}));
}

// SLV-145: findings with the same text at the same place are one finding,
// listed once and counted once. The same text on another line, and another
// text on the same line, stay.
TEST(Silver, TheSameFindingAtTheSamePlaceIsOne) {
  Fixture r;
  const std::string room = "std::ostringstream may grow beyond 24 characters (raise --vector-growth)";
  r.prover.answer = std::vector<ProofFailure>{{room, "/src/x.cpp", 17, ""},
                                              {room, "/src/x.cpp", 17, ""},
                                              {room, "/src/x.cpp", 17, ""},
                                              {room, "/src/x.cpp", 18, ""},
                                              {"division by zero in a / b", "/src/x.cpp", 17, ""}};
  run(r, {fn("a")});
  const Verdict& v = r.verdicts.at("usr:a");
  EXPECT_EQ(v.reason, "division by zero in a / b at x.cpp:17 (+2 more)");
  EXPECT_EQ(v.findings, (std::vector<std::string>{"x.cpp:17: " + room, "x.cpp:18: " + room,
                                                  "x.cpp:17: division by zero in a / b"}));
}

// SLV-145: a run-time error is reported before a finding of the model
// (a container that may grow beyond it), which only says where the model
// ends, also when the prover gives the limit first.
TEST(Silver, AnErrorIsReportedBeforeAFindingOfTheModel) {
  Fixture r;
  r.prover.answer = std::vector<ProofFailure>{
      {"std::vector may grow beyond 24 elements (raise --vector-growth)", "/src/x.cpp", 21, ""},
      {"precondition of 'std::span::subspan': offset <= size()", "/src/x.cpp", 24, ""}};
  run(r, {fn("a")});
  const Verdict& v = r.verdicts.at("usr:a");
  EXPECT_EQ(v.reason, "precondition of 'std::span::subspan': offset <= size() at x.cpp:24 (+1 more)");
  // the list keeps the prover's order
  EXPECT_EQ(v.findings.front(), "x.cpp:21: std::vector may grow beyond 24 elements (raise --vector-growth)");
}

TEST(Silver, NoFindingsWhenSilver) {
  Fixture r;
  run(r, {fn("a")});
  EXPECT_TRUE(r.verdicts.at("usr:a").findings.empty());
}

// SLV-107: cbmc names a call's value by the called function's C name; the
// reason names the C++ call. A longer name is not a function of the program.
TEST(Silver, ReasonNamesTheCallNotItsCValue) {
  Fixture r;
  r.prover.answer = std::vector<ProofFailure>{
      {"division by zero in 100 / (return_value_c_b + return_value_c_bx)", "/src/x.cpp", 7, ""}};
  run(r, {fn("a", {"b"}), fn("b")});
  EXPECT_EQ(r.verdicts.at("usr:a").reason, "division by zero in 100 / (b(...) + return_value_c_bx) at x.cpp:7");
}

TEST(Silver, IndexOutOfRangeTipsAt) {
  Fixture r;
  r.prover.answer = std::vector<ProofFailure>{
      {"precondition of 'std::vector::operator[]': index < size()", "/src/x.cpp", 7, ""}};
  run(r, {fn("a")});
  EXPECT_EQ(r.verdicts.at("usr:a").reason,
            "precondition of 'std::vector::operator[]': index < size() at x.cpp:7 (prove it, or use at() to throw "
            "std::out_of_range instead)");
  Fixture s;
  s.prover.answer = std::vector<ProofFailure>{
      {"precondition of 'std::string::operator[]': index <= size()", "/src/x.cpp", 7, ""}};
  run(s, {fn("a")});
  EXPECT_TRUE(s.verdicts.at("usr:a").reason.ends_with("(prove it, or use at() to throw std::out_of_range instead)"));
}

TEST(Silver, NoAtTipWithoutAt) {
  for (const char* d : {"precondition of 'std::span::operator[]': index < size()",
                        "precondition of 'std::vector::front': !empty()",
                        "precondition of 'std::vector::at': index < size()", "array index out of bounds"}) {
    Fixture r;
    r.prover.answer = std::vector<ProofFailure>{{d, "/src/x.cpp", 7, ""}};
    run(r, {fn("a")});
    EXPECT_EQ(r.verdicts.at("usr:a").reason, std::string(d) + " at x.cpp:7");
  }
}

TEST(Silver, MissingBodyIsReportedAsMissingContractWithCppName) {
  Fixture r;
  FunctionFacts a = fn("a");
  a.c->value().contracts = {{"std__hypot__float__float", "std::hypot"}};
  r.prover.answer = std::vector<ProofFailure>{{"no body", "", 0, "std__hypot__float__float"}};
  run(r, {a});
  EXPECT_EQ(r.verdicts.at("usr:a").reason, "no contract for 'std::hypot'");
}

// SLV-21: a call with no contract gives any result, so a finding after it
// (a postcondition that reads the result) may come from a value no run
// has: the missing contract is the reason, also when the prover lists the
// other finding first.
TEST(Silver, MissingContractIsReportedBeforeAnError) {
  Fixture r;
  FunctionFacts a = fn("a");
  a.c->value().contracts = {{"std__popcount__unsigned_int", "std::popcount"}};
  r.prover.answer = std::vector<ProofFailure>{{"postcondition of 'a'", "/src/x.cpp", 5, ""},
                                              {"no body", "", 0, "std__popcount__unsigned_int"}};
  run(r, {a});
  const Verdict& v = r.verdicts.at("usr:a");
  EXPECT_EQ(v.reason, "no contract for 'std::popcount' (+1 more)");
  EXPECT_EQ(v.findings.front(), "x.cpp:5: postcondition of 'a'");
}

TEST(Silver, UnsupportedFormsKeepTheirHintsAndRuleDecisions) {
  Fixture r;
  FunctionFacts a = fn("a"), b = fn("b"), c = fn("c");
  a.c = std::unexpected(std::string("type std::ranges::min_max_result<int *> (trusted type) is not supported yet"));
  b.c = std::unexpected(std::string("comparison of the pointer member 'p' with another pointer "
                                   "(not translated: the model's objects are separate)"));
  c.c = std::unexpected(std::string("recursive type Node (not translated yet)"));
  run(r, {a, b, c});
  EXPECT_EQ(r.verdicts.at("usr:a").reason, "Silver does not handle type std::ranges::min_max_result<int *> "
                                           "(trusted type) yet. Use indices to keep track of the minimum and maximum");
  EXPECT_EQ(pork::notSilverKind(r.verdicts.at("usr:a").reason), "not supported yet");
  EXPECT_EQ(pork::notSilverKind(r.verdicts.at("usr:b").reason), "outside Silver");
  EXPECT_TRUE(r.verdicts.at("usr:b").reason.ends_with("(SLV-201)"));
  EXPECT_EQ(r.verdicts.at("usr:c").reason, "Silver does not handle recursive type Node yet");
}

TEST(Silver, UntranslatableCalleeIsNamed) {
  Fixture r;
  FunctionFacts b = fn("b");
  b.c = std::unexpected(std::string("statement X is not supported"));
  run(r, {fn("a", {"b"}), b});
  // Anroparen nämner bara den anropade, inte dess hinder (de står i b:s dom).
  EXPECT_EQ(r.verdicts.at("usr:a").reason, "Silver does not handle 'b' yet");
  EXPECT_EQ(r.verdicts.at("usr:b").reason, "Silver does not handle statement X yet");
  EXPECT_TRUE(r.prover.programs.empty());
}

TEST(Silver, UntranslatableCalleeIsNamedWithTheCallSite) {
  Fixture r;
  FunctionFacts a = fn("a", {"b"});
  a.callees.at("usr:b").at = "x.cpp:79";
  FunctionFacts b = fn("b");
  b.c = std::unexpected(std::string("statement X is not supported"));
  run(r, {a, b});
  EXPECT_EQ(r.verdicts.at("usr:a").reason, "Silver does not handle 'b' yet (called at x.cpp:79)");
}

TEST(Silver, UntranslatableIndirectCalleeIsNamedWithTheCallThatLeadsThere) {
  Fixture r;
  FunctionFacts a = fn("a", {"h"});
  a.callees.at("usr:h").at = "x.cpp:5";
  FunctionFacts b = fn("b");
  b.c = std::unexpected(std::string("statement X is not supported"));
  run(r, {a, fn("h", {"b"}), b});
  EXPECT_EQ(r.verdicts.at("usr:a").reason, "Silver does not handle 'b' yet (called at x.cpp:5 through 'h')");
}

TEST(Silver, TrustedCalleeIsLeftToItsContract) {
  Fixture r;
  FunctionFacts t = fn("t");
  t.trusted = true;
  t.c.reset();
  FactsMap facts{{"usr:a", fn("a", {"t"})}, {"usr:t", t}};
  r.verdicts = {{"usr:a", Verdict::stone()}, {"usr:t", Verdict::trust()}};
  pork::silver(facts, r.verdicts, r.prover);
  EXPECT_EQ(r.verdicts.at("usr:a").kind, Verdict::Kind::silver);
  EXPECT_EQ(r.verdicts.at("usr:t").kind, Verdict::Kind::trusted);
  EXPECT_EQ(r.prover.programs.size(), 1u);
}

TEST(Silver, NotStoneIsNotProved) {
  Fixture r;
  FactsMap facts{{"usr:a", fn("a")}};
  r.verdicts = {{"usr:a", Verdict::notStone("uses global")}};
  pork::silver(facts, r.verdicts, r.prover);
  EXPECT_EQ(r.verdicts.at("usr:a"), Verdict::notStone("uses global"));
  EXPECT_TRUE(r.prover.programs.empty());
}

TEST(Silver, ProverErrorKeepsStone) {
  Fixture r;
  r.prover.answer = std::unexpected(pork::ProverError{"cbmc not found"});
  run(r, {fn("a")});
  EXPECT_EQ(r.verdicts.at("usr:a").kind, Verdict::Kind::stone);
  EXPECT_EQ(r.verdicts.at("usr:a").reason, "prover failed: cbmc not found");
}

TEST(Silver, ModelAssumptionsOfAllPartsAreAddedWhenProved) {
  Fixture r;
  FunctionFacts a = fn("a", {"b"});
  a.c->value().harnessBounded = true;
  FunctionFacts b = fn("b");
  b.c->value().assumptions = {"std::vector size <= 16"};
  run(r, {a, b});
  EXPECT_EQ(r.verdicts.at("usr:a").assumptions, (pork::Assumptions{"std::vector size <= 16"}));
}

// SLV-128: a bounded type with no input of a bounded size (a vector the
// function builds itself) is no bound: no size assumption, no bound.
TEST(Silver, BoundedTypeWithoutBoundedInputsIsNoBound) {
  Fixture r;
  FunctionFacts a = fn("a");
  a.c->value().bounded = true;
  a.c->value().sizeBound = 16;
  a.c->value().assumptions = {"std::vector size <= 16", "std::vector::push_back"};
  run(r, {a});
  EXPECT_EQ(r.verdicts.at("usr:a").kind, Verdict::Kind::silver);
  EXPECT_EQ(r.verdicts.at("usr:a").sizeBound, 0u);
  EXPECT_EQ(r.verdicts.at("usr:a").assumptions, (pork::Assumptions{"std::vector::push_back"}));
}

// SLV-18, SLV-128: a caller that takes a called function by its contract,
// whose own proof holds only up to the bound, is silver only up to it too.
TEST(Silver, ContractOfABoundedCalleeBoundsTheCaller) {
  Fixture r;
  FunctionFacts a = fn("a", {"b"});
  FunctionFacts b = fn("b");
  b.c->value().contract = "<contract b>";
  b.c->value().harnessBounded = true;
  b.c->value().sizeBound = 16;
  b.c->value().assumptions = {"std::span size <= 16"};
  run(r, {a, b});
  EXPECT_EQ(r.verdicts.at("usr:a").kind, Verdict::Kind::silver);
  EXPECT_EQ(r.verdicts.at("usr:a").sizeBound, 16u);
  EXPECT_TRUE(r.verdicts.at("usr:a").assumptions.contains("std::span size <= 16"));
}

TEST(Silver, ModelAssumptionsAreNotAddedWhenNotProved) {
  Fixture r;
  FunctionFacts a = fn("a");
  a.c->value().assumptions = {"std::vector size <= 16"};
  r.prover.answer = std::vector<ProofFailure>{{"overflow", "x.cpp", 1, ""}};
  run(r, {a});
  EXPECT_TRUE(r.verdicts.at("usr:a").assumptions.empty());
}

namespace {

// Svarar efter programmets innehåll, och räknar hur många som körs samtidigt.
class ConcurrentProver : public pork::IProver {
 public:
  std::atomic<int> running{0};
  std::atomic<int> peak{0};
  std::string configuration() const override { return "concurrent"; }
  pork::ProofResult prove(const std::string& p) override {
    int now = ++running;
    for (int seen = peak; now > seen && !peak.compare_exchange_weak(seen, now);) {
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    --running;
    if (p.find("<def bad") != std::string::npos)
      return std::vector<ProofFailure>{{"overflow", "a.cpp", 3, ""}};
    return std::vector<ProofFailure>{};
  }
};

}  // namespace

TEST(Silver, ParallelJobsGiveSameVerdictsAsSequential) {
  FactsMap facts;
  std::map<std::string, Verdict> verdicts;
  for (const auto* name : {"a", "bad1", "b", "bad2", "c", "d"}) {
    FunctionFacts f = fn(name);
    facts.emplace(f.usr, f);
    verdicts.emplace(f.usr, Verdict::stone());
  }
  ConcurrentProver prover;
  pork::silver(facts, verdicts, prover, 4);
  EXPECT_GT(prover.peak.load(), 1);
  EXPECT_LE(prover.peak.load(), 4);
  for (const auto* ok : {"a", "b", "c", "d"}) EXPECT_EQ(verdicts.at(std::string("usr:") + ok).kind, Verdict::Kind::silver);
  for (const auto* bad : {"bad1", "bad2"}) {
    const Verdict& v = verdicts.at(std::string("usr:") + bad);
    EXPECT_EQ(v.kind, Verdict::Kind::stone);
    EXPECT_EQ(v.reason, "overflow at a.cpp:3");
  }
}

namespace {

// Underkänner program som innehåller definitionen av en funktion vars namn
// börjar med "bad" (dess eget eftervillkor håller inte).
class ByContentProver : public pork::IProver {
 public:
  std::vector<std::string> programs;
  std::string configuration() const override { return "by-content"; }
  pork::ProofResult prove(const std::string& p) override {
    programs.push_back(p);
    if (p.find("<def bad") != std::string::npos)
      return std::vector<ProofFailure>{{"postcondition of 'bad'", "x.cpp", 1, ""}};
    return std::vector<ProofFailure>{};
  }
};

FunctionFacts withPost(FunctionFacts f) {
  (*f.c)->contract = "<contract " + f.name + ">";
  return f;
}

std::map<std::string, Verdict> runAll(ByContentProver& prover, std::initializer_list<FunctionFacts> fs) {
  FactsMap facts;
  std::map<std::string, Verdict> verdicts;
  for (const auto& f : fs) {
    facts.emplace(f.usr, f);
    verdicts.emplace(f.usr, Verdict::stone());
  }
  pork::silver(facts, verdicts, prover);
  return verdicts;
}

}  // namespace

TEST(Silver, ExceptionalCallNeedsTheExactTranslatedContract) {
  ByContentProver prover;
  auto caller = fn("caller", {"target"});
  auto target = withPost(fn("target"));
  (*target.c)->exitType = "std::runtime_error";
  (*target.c)->exitGuard = "n < 0";
  auto verdict = [&] { return runAll(prover, {caller, target}).at("usr:caller").kind; };
  EXPECT_EQ(verdict(), Verdict::Kind::stone);  // no exceptional continuation
  (*caller.c)->exitCalls[target.usr] = "std::logic_error";
  EXPECT_EQ(verdict(), Verdict::Kind::stone);
  (*caller.c)->exitCalls[target.usr] = (*target.c)->exitType;
  EXPECT_EQ(verdict(), Verdict::Kind::silver);
  (*target.c)->contract.clear();
  EXPECT_EQ(verdict(), Verdict::Kind::stone);
  EXPECT_EQ(runAll(prover, {caller}).at("usr:caller").kind, Verdict::Kind::stone);
}

TEST(Silver, CatchingAnExceptionCannotRepairAnUnprovedContract) {
  ByContentProver prover;
  auto caller = fn("caught", {"forward"});
  auto forward = withPost(fn("forward", {"bad"}));
  auto bad = withPost(fn("bad"));
  (*forward.c)->exitType = (*bad.c)->exitType = "std::runtime_error";
  (*forward.c)->exitGuard = (*bad.c)->exitGuard = "n < 0";
  (*caller.c)->exitCalls[forward.usr] = (*forward.c)->exitType;
  (*forward.c)->exitCalls[bad.usr] = (*bad.c)->exitType;
  auto v = runAll(prover, {caller, forward, bad});
  EXPECT_EQ(v.at("usr:bad").kind, Verdict::Kind::stone);
  EXPECT_EQ(v.at("usr:forward").kind, Verdict::Kind::stone);
  EXPECT_EQ(v.at("usr:caught").kind, Verdict::Kind::stone);
  EXPECT_EQ(v.at("usr:caught").reason, "relies on the unproven exceptional contract of 'forward'");
}

TEST(Silver, CalleeWithPostIsUsedAsContractAndNotFollowed) {
  ByContentProver prover;
  runAll(prover, {fn("a", {"b"}), withPost(fn("b", {"c"})), fn("c")});
  auto it = std::ranges::find_if(prover.programs, [](const std::string& p) { return p.find("<entry a>") != std::string::npos; });
  ASSERT_NE(it, prover.programs.end());
  EXPECT_NE(it->find("<contract b>"), std::string::npos);
  EXPECT_EQ(it->find("<def b>"), std::string::npos);
  EXPECT_EQ(it->find("<def c>"), std::string::npos);  // b:s anrop följs inte
}

TEST(Silver, CalleeWithPostIsProvedWithItsOwnDefinition) {
  ByContentProver prover;
  runAll(prover, {withPost(fn("b"))});
  ASSERT_EQ(prover.programs.size(), 1u);
  EXPECT_NE(prover.programs[0].find("<def b>"), std::string::npos);
  EXPECT_EQ(prover.programs[0].find("<contract b>"), std::string::npos);
}

TEST(Silver, CallerOfUnprovedPostconditionIsNotSilverAlongTheChain) {
  ByContentProver prover;
  auto v = runAll(prover, {fn("a", {"b"}), withPost(fn("b", {"bad"})), withPost(fn("bad"))});
  EXPECT_EQ(v.at("usr:bad").kind, Verdict::Kind::stone);
  EXPECT_EQ(v.at("usr:b").kind, Verdict::Kind::stone);
  EXPECT_EQ(v.at("usr:b").reason, "relies on the unproven postcondition of 'bad'");
  EXPECT_EQ(v.at("usr:a").kind, Verdict::Kind::stone);
  EXPECT_EQ(v.at("usr:a").reason, "relies on the unproven postcondition of 'b'");
}

TEST(Silver, FunctionsTheConditionsCallAreIncludedEvenWithoutABodyCall) {
  ByContentProver prover;
  FunctionFacts a = fn("a");
  (*a.c)->contractCallees.insert("usr:inv");  // t.ex. en typinvariant
  runAll(prover, {a, fn("inv")});
  auto it = std::ranges::find_if(prover.programs, [](const std::string& p) { return p.find("<entry a>") != std::string::npos; });
  ASSERT_NE(it, prover.programs.end());
  EXPECT_NE(it->find("<def inv>"), std::string::npos);
}

// STN-83: a constructor used only to build a thrown object is not in
// the C code, so it neither blocks the proof nor is part of it.
TEST(Silver, CalleesOnlyInAThrowAreLeftOutOfTheProof) {
  ByContentProver prover;
  FunctionFacts a = fn("a", {"ctor"});
  (*a.c)->throwOnly.insert("usr:ctor");
  FunctionFacts ctor = fn("ctor");
  ctor.c = std::unexpected(std::string("type std::__cow_string is not supported yet"));
  auto v = runAll(prover, {a, ctor});
  EXPECT_EQ(v.at("usr:a").kind, Verdict::Kind::silver);
  auto it = std::ranges::find_if(prover.programs, [](const std::string& p) { return p.find("<entry a>") != std::string::npos; });
  ASSERT_NE(it, prover.programs.end());
  EXPECT_EQ(it->find("<def ctor>"), std::string::npos);
}

namespace {

// Svarar på självtestet (<sat>) och beviset var för sig.
class SelfTestProver : public pork::IProver {
 public:
  SelfTestProver(std::vector<ProofFailure> s, std::vector<ProofFailure> p) : sat(std::move(s)), proof(std::move(p)) {}
  std::vector<ProofFailure> sat, proof;
  std::string configuration() const override { return "self-test"; }
  pork::ProofResult prove(const std::string& p) override {
    return p.find("<sat>") != std::string::npos ? sat : proof;
  }
};

Verdict withSelfTest(std::vector<ProofFailure> sat, std::vector<ProofFailure> proof = {}) {
  FunctionFacts a = fn("a");
  (*a.c)->satisfiable = "<sat>";
  FactsMap facts{{a.usr, a}};
  std::map<std::string, Verdict> verdicts{{a.usr, Verdict::stone()}};
  SelfTestProver prover(std::move(sat), std::move(proof));
  pork::silver(facts, verdicts, prover);
  return verdicts.at(a.usr);
}

}  // namespace

TEST(Silver, DomainWitnessOnlyRecoversInconclusiveSelfTests) {
  struct Prover : pork::IProver {
    pork::ProofResult self, domain;
    std::string configuration() const override { return "domain"; }
    pork::ProofResult prove(const std::string& p) override {
      if (!p.ends_with("<sat>")) return std::vector<ProofFailure>{};
      return p.starts_with(pork::kApplyProofBound) ? domain : self;
    }
  } prover;
  auto f = fn("a");
  (**f.c).satisfiable = "<sat>";
  (**f.c).proofDomain = "x < 4";
  FactsMap facts{{f.usr, f}};
  auto check = [&]() {
    std::map<std::string, Verdict> verdicts{{f.usr, Verdict::stone()}};
    pork::silver(facts, verdicts, prover);
    return verdicts.at(f.usr).kind;
  };
  const ProofFailure marker{pork::kSatisfiableMarker, "a.cpp", 1, ""};
  prover.domain = std::vector{marker};
  prover.self = std::unexpected(pork::ProverError{"conflicts", false, 50});
  EXPECT_EQ(check(), Verdict::Kind::silver);
  prover.self = std::vector<ProofFailure>{};
  EXPECT_EQ(check(), Verdict::Kind::stone);
  prover.self = std::unexpected(pork::ProverError{"tool failed"});
  EXPECT_EQ(check(), Verdict::Kind::stone);
  prover.self = std::unexpected(pork::ProverError{"memory", false, 0, 100});
  EXPECT_EQ(check(), Verdict::Kind::stone);
  prover.self = std::unexpected(pork::ProverError{"timeout", true});
  prover.domain = std::vector{marker, ProofFailure{"error", "a.cpp", 1, ""}};
  EXPECT_EQ(check(), Verdict::Kind::stone);
  prover.domain = std::vector<ProofFailure>{};
  EXPECT_EQ(check(), Verdict::Kind::stone);
}

TEST(Silver, SelfTestThatFailsMeansThePreconditionsCanHold) {
  Verdict v = withSelfTest({{pork::kSatisfiableMarker, "x.cpp", 1, ""}});
  EXPECT_EQ(v.kind, Verdict::Kind::silver);
}

TEST(Silver, SelfTestThatHoldsMeansThePreconditionsContradict) {
  Verdict v = withSelfTest({});
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_NE(v.reason.find("preconditions can never hold"), std::string::npos);
}

TEST(Silver, UnwindingCanHideAPreconditionWitness) {
  const ProofFailure limit{pork::loopBoundFailure(64), "x.cpp", 1, ""};
  Verdict v = withSelfTest({limit});
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_EQ(v.reason, pork::loopBoundFailure(64) + " at x.cpp:1");

  // A witness on another path still leaves the verdict to the safety proof.
  v = withSelfTest({limit, {pork::kSatisfiableMarker, "x.cpp", 1, ""}}, {{"division by zero", "x.cpp", 2, ""}});
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_EQ(v.reason, "division by zero at x.cpp:2");
}

TEST(Silver, ProofFailuresAreReportedWhenThePreconditionsCanHold) {
  Verdict v = withSelfTest({{pork::kSatisfiableMarker, "x.cpp", 1, ""}}, {{"division by zero", "x.cpp", 2, ""}});
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_EQ(v.reason, "division by zero at x.cpp:2");
}

TEST(Silver, WantedLimitsTheRootsButNotTheCallees) {
  Fixture r;
  FactsMap facts;
  for (const auto& f : {fn("root", {"helper"}), fn("helper")}) {
    facts.emplace(f.usr, f);
    r.verdicts.emplace(f.usr, Verdict::stone());
  }

  pork::silver(facts, r.verdicts, r.prover, 1, [](const FunctionFacts& f) { return f.name == "root"; });

  ASSERT_EQ(r.prover.programs.size(), 1u);
  EXPECT_NE(r.prover.programs[0].find("<def helper>"), std::string::npos);
  EXPECT_EQ(r.verdicts.at("usr:root").kind, Verdict::Kind::silver);
  EXPECT_EQ(r.verdicts.at("usr:helper"), Verdict::stone());
}

// Granskning 2: --only får inte sänka en vald funktion. Beviset för
// root bygger på dep:s eftervillkor; dep är inte vald men ska ändå bevisas,
// annars blir root "relies on the unproven postcondition of 'dep'".
TEST(Silver, WantedStillProvesThePostconditionsTheRootReliesOn) {
  ByContentProver prover;
  FactsMap facts;
  std::map<std::string, Verdict> verdicts;
  for (const auto& f : {fn("root", {"dep"}), withPost(fn("dep"))}) {
    facts.emplace(f.usr, f);
    verdicts.emplace(f.usr, Verdict::stone());
  }
  pork::silver(facts, verdicts, prover, 1, [](const FunctionFacts& f) { return f.name == "root"; });
  EXPECT_EQ(verdicts.at("usr:root").kind, Verdict::Kind::silver) << verdicts.at("usr:root").reason;
  EXPECT_EQ(verdicts.at("usr:dep").kind, Verdict::Kind::silver);
  EXPECT_EQ(prover.programs.size(), 2u);
}

// Och ett eftervillkor som inte håller sänker fortfarande den valda.
TEST(Silver, WantedRootIsStillLoweredByAFailingPostcondition) {
  ByContentProver prover;
  FactsMap facts;
  std::map<std::string, Verdict> verdicts;
  for (const auto& f : {fn("root", {"bad"}), withPost(fn("bad"))}) {
    facts.emplace(f.usr, f);
    verdicts.emplace(f.usr, Verdict::stone());
  }
  pork::silver(facts, verdicts, prover, 1, [](const FunctionFacts& f) { return f.name == "root"; });
  EXPECT_EQ(verdicts.at("usr:root").kind, Verdict::Kind::stone);
  EXPECT_EQ(verdicts.at("usr:root").reason, "relies on the unproven postcondition of 'bad'");
}

// SLV-100: --silver-function. Bevisaren körs bara för den valda funktionen
// och det dess bevis bygger på; övriga får ett sparat svar eller inget.
namespace {

class SavingProver : public ByContentProver {
 public:
  std::map<std::string, pork::ProofResult> saves;  // del av programmet -> sparat svar
  std::optional<pork::ProofResult> saved(const std::string& p) override {
    for (const auto& [part, r] : saves)
      if (p.find(part) != std::string::npos) return r;
    return std::nullopt;
  }
};

std::map<std::string, Verdict> runChosen(SavingProver& prover, std::initializer_list<FunctionFacts> fs,
                                         const std::string& chosen) {
  FactsMap facts;
  std::map<std::string, Verdict> verdicts;
  for (const auto& f : fs) {
    facts.emplace(f.usr, f);
    verdicts.emplace(f.usr, Verdict::stone());
  }
  pork::silver(facts, verdicts, prover, 1, {}, [&](const FunctionFacts& f) { return f.name == chosen; });
  return verdicts;
}

}  // namespace

TEST(Silver, ChosenFunctionAndThePostconditionsItReliesOnAreProved) {
  SavingProver prover;
  auto v = runChosen(prover, {fn("root", {"dep"}), withPost(fn("dep")), fn("other")}, "root");
  EXPECT_EQ(v.at("usr:root").kind, Verdict::Kind::silver) << v.at("usr:root").reason;
  EXPECT_EQ(v.at("usr:dep").kind, Verdict::Kind::silver);
  EXPECT_EQ(prover.programs.size(), 2u);  // root och dep, inte other
  EXPECT_EQ(v.at("usr:other").kind, Verdict::Kind::stone);
  EXPECT_EQ(v.at("usr:other").reason, "not proved in this run (not chosen by --silver-function)");
}

TEST(Silver, NotChosenFunctionGetsItsSavedAnswer) {
  SavingProver prover;
  prover.saves.emplace("<entry other>", std::vector<ProofFailure>{});
  prover.saves.emplace("<entry slow>", std::unexpected(pork::ProverError{"cbmc timed out after 10 s (cached)", true}));
  auto v = runChosen(prover, {fn("root"), fn("other"), fn("slow")}, "root");
  EXPECT_EQ(prover.programs.size(), 1u);
  EXPECT_EQ(v.at("usr:other").kind, Verdict::Kind::silver);
  EXPECT_EQ(v.at("usr:slow").reason, "prover failed: cbmc timed out after 10 s (cached)");
}

// Ett eftervillkor som inte bevisades i körningen räknas inte som bevisat.
TEST(Silver, CallerNotChosenDoesNotBecomeSilverOnAnUnprovedPostcondition) {
  SavingProver prover;
  prover.saves.emplace("<entry caller>", std::vector<ProofFailure>{});
  auto v = runChosen(prover, {fn("caller", {"dep"}), withPost(fn("dep")), fn("root")}, "root");
  EXPECT_EQ(v.at("usr:dep").reason, "not proved in this run (not chosen by --silver-function)");
  EXPECT_EQ(v.at("usr:caller").kind, Verdict::Kind::stone);
  EXPECT_NE(v.at("usr:caller").reason.find("unproven postcondition of 'dep'"), std::string::npos);
}

// SLV-89: en gräns (tid, minne, konflikter) markerar domen; ett annat fel inte.
TEST(Silver, AnswerWithinNoLimitIsMarked) {
  for (auto [error, marked] : {std::pair{pork::ProverError{"cbmc timed out after 10 s", true}, true},
                               std::pair{pork::ProverError{"cbmc ran out of memory at 300 MB", false, 0, 300}, true},
                               std::pair{pork::ProverError{"solver gave up after 5 conflicts", false, 5}, true},
                               std::pair{pork::ProverError{"cbmc not found"}, false}}) {
    Fixture r;
    r.prover.answer = std::unexpected(error);
    run(r, {fn("f")});
    EXPECT_EQ(r.verdicts.at("usr:f").limitHit, marked) << error.message;
    EXPECT_EQ(r.verdicts.at("usr:f").kind, Verdict::Kind::stone);
  }
}

// SLV-16, SLV-89: a timeout of a proof with a loop or a recursion that
// runs as often as the inputs say names it and points to a precondition,
// not to more time.
TEST(Silver, TimeoutNamesTheLoopThatRunsAsTheInputsSay) {
  Fixture r;
  r.prover.answer = std::unexpected(pork::ProverError{"cbmc timed out after 10 s (raise --silver-timeout)", true});
  FunctionFacts f = fn("f");
  f.c->value().openRounds = {"the loop at line 2"};
  run(r, {f});
  EXPECT_EQ(r.verdicts.at("usr:f").reason,
            "prover failed: cbmc timed out after 10 s; the loop at line 2 runs as often as the inputs say: a "
            "precondition that bounds them makes the proof smaller (SLV-16)");
  EXPECT_TRUE(r.verdicts.at("usr:f").limitHit);
}

TEST(Silver, BoundSearchCapsAttemptsPerFunctionAndRun) {
  auto candidate = [](const std::string& name) {
    auto f = fn(name);
    auto& c = **f.c;
    c.boundWitness = "<witness>";
    for (unsigned i = 1; i <= 8; ++i) c.boundCandidates.push_back("x <= " + std::to_string(i));
    return f;
  };
  Fixture r;
  r.prover.answer = std::unexpected(pork::ProverError{"cbmc timed out", true});
  run(r, {candidate("a"), candidate("b"), candidate("c"), candidate("d"), candidate("e")});
  EXPECT_EQ(std::ranges::count_if(r.prover.programs, [](const auto& p) { return p.ends_with("<witness>"); }), 24);
  for (const auto& p : r.prover.programs) EXPECT_FALSE(p.contains("x <= 7"));
  unsigned skipped = 0;
  for (const auto& [id, v] : r.verdicts) {
    EXPECT_FALSE(v.reason.contains("PORK_PROVED_FOR"));
    if (v.reason.contains("bound search skipped: run budget exhausted")) ++skipped;
    else {
      EXPECT_TRUE(v.reason.contains("bound search inconclusive, tried x <= 1"));
      EXPECT_TRUE(v.reason.contains("x <= 6"));
      EXPECT_FALSE(v.reason.contains("x <= 7"));
    }
  }
  EXPECT_EQ(skipped, 1u);
}

TEST(Silver, BoundSearchAlsoRunsAtAConflictLimit) {
  Fixture r;
  auto f = fn("f");
  (**f.c).boundWitness = "<witness>";
  (**f.c).boundCandidates = {"x <= 16"};
  r.prover.answer = std::unexpected(pork::ProverError{"conflicts", false, 100});
  run(r, {f});
  ASSERT_EQ(r.prover.programs.size(), 2u);
  EXPECT_TRUE(r.prover.programs.back().ends_with("<witness>"));
}

TEST(Silver, BoundSearchSkipsMemoryAndToolErrors) {
  auto f = fn("f");
  (**f.c).boundWitness = "<witness>";
  (**f.c).boundCandidates = {"x <= 16"};
  for (auto error : {pork::ProverError{"memory", false, 0, 100},
                     pork::ProverError{"tool failed"}}) {
    Fixture r;
    r.prover.answer = std::unexpected(error);
    run(r, {f});
    EXPECT_EQ(r.prover.programs.size(), 1u);
  }
}

TEST(Silver, InlinedHintsKeepTheirFunctionAndFile) {
  Fixture r;
  r.prover.answer = std::unexpected(pork::ProverError{"cbmc timed out", true});
  auto f = fn("caller", {"first", "second"});
  auto g = fn("first"), h = fn("second");
  f.file = g.file = "src/caller.cpp";
  h.file = "include/helper.hpp";
  (**g.c).openRounds = {"the loop at line 64"};
  (**h.c).openRounds = {"the recursive call at line 64"};
  run(r, {f, g, h});
  const auto& reason = r.verdicts.at(f.usr).reason;
  EXPECT_TRUE(reason.contains("the loop at line 64 (in first)")) << reason;
  EXPECT_TRUE(reason.contains("the recursive call at helper.hpp:64 (in second)")) << reason;
}

// SLV-192: without such a loop, a timeout names the products of two values
// that the inputs choose, and keeps the advice on time.
TEST(Silver, TimeoutNamesTheProductOfTwoValues) {
  Fixture r;
  r.prover.answer = std::unexpected(pork::ProverError{"cbmc timed out after 10 s (raise --silver-timeout)", true});
  FunctionFacts f = fn("f");
  f.c->value().openProducts = {"the product at line 5", "the product at line 12", "the product at line 7"};
  run(r, {f});
  EXPECT_EQ(r.verdicts.at("usr:f").reason,
            "prover failed: cbmc timed out after 10 s (raise --silver-timeout); the product at line 5, the "
            "product at line 7 and 1 more multiply two values that the inputs choose: a precondition that "
            "bounds one of them makes the proof smaller (SLV-192)");
  EXPECT_TRUE(r.verdicts.at("usr:f").limitHit);
}

TEST(Silver, TimeoutWithALoopAsTheInputsSayDoesNotNameProducts) {
  Fixture r;
  r.prover.answer = std::unexpected(pork::ProverError{"cbmc timed out after 10 s (raise --silver-timeout)", true});
  FunctionFacts f = fn("f");
  f.c->value().openRounds = {"the loop at line 2"};
  f.c->value().openProducts = {"the product at line 5"};
  run(r, {f});
  EXPECT_EQ(r.verdicts.at("usr:f").reason,
            "prover failed: cbmc timed out after 10 s; the loop at line 2 runs as often as the inputs say: a "
            "precondition that bounds them makes the proof smaller (SLV-16)");
}

TEST(Silver, ModelCostHintRequiresASafetyTimeout) {
  auto f = fn("f");
  f.c->value().modelCosts = {"the string append at line 4", "the string append at line 11",
                              "the string append at line 9"};
  Fixture timeout;
  timeout.prover.answer = std::unexpected(pork::ProverError{"cbmc timed out after 10 s", true});
  run(timeout, {f});
  EXPECT_TRUE(timeout.verdicts.at(f.usr).reason.contains(
      "possible model cost from the string append at line 4, the string append at line 9 and 1 more"));
  Fixture conflict;
  conflict.prover.answer = std::unexpected(pork::ProverError{"conflicts", false, 100});
  run(conflict, {f});
  EXPECT_FALSE(conflict.verdicts.at(f.usr).reason.contains("model cost"));
}

TEST(Silver, FloatArithmeticHintRequiresATimeout) {
  auto f = fn("f");
  f.c->value().openFloatOperations = {"the floating-point division at line 3"};
  Fixture timeout;
  timeout.prover.answer = std::unexpected(pork::ProverError{"cbmc timed out after 10 s", true});
  run(timeout, {f});
  EXPECT_TRUE(timeout.verdicts.at(f.usr).reason.contains("possible proof cost from the floating-point division"));

  Fixture conflictLimit;
  conflictLimit.prover.answer = std::unexpected(pork::ProverError{"conflicts", false, 100});
  run(conflictLimit, {f});
  EXPECT_FALSE(conflictLimit.verdicts.at(f.usr).reason.contains("floating-point division"));
}

TEST(Silver, TimeoutNamesFloatingPointAndKeepsTheLoopHint) {
  Fixture r;
  r.prover.answer = std::unexpected(pork::ProverError{"cbmc timed out after 10 s", true});
  auto f = fn("f");
  f.c->value().openRounds = {"the loop at line 2"};
  f.c->value().openFloatOperations = {"the floating-point division at line 3"};
  run(r, {f});
  const auto& reason = r.verdicts.at(f.usr).reason;
  EXPECT_TRUE(reason.contains("the loop at line 2 runs as often as the inputs say"));
  EXPECT_TRUE(reason.contains("possible proof cost from the floating-point division"));
}

TEST(Silver, TimeoutWithoutSuchALoopKeepsItsAdvice) {
  Fixture r;
  r.prover.answer = std::unexpected(pork::ProverError{"cbmc timed out after 10 s (raise --silver-timeout)", true});
  run(r, {fn("f")});
  EXPECT_EQ(r.verdicts.at("usr:f").reason, "prover failed: cbmc timed out after 10 s (raise --silver-timeout)");
}

TEST(Silver, OtherProverErrorsDoNotNameTheLoop) {
  Fixture r;
  r.prover.answer = std::unexpected(pork::ProverError{"cbmc not found"});
  FunctionFacts f = fn("f");
  f.c->value().openRounds = {"the loop at line 2", "the recursive call at line 5", "the loop at line 9"};
  run(r, {f});
  EXPECT_EQ(r.verdicts.at("usr:f").reason, "prover failed: cbmc not found");
}

TEST(Silver, TimeoutNamesTwoAndCountsTheRest) {
  Fixture r;
  r.prover.answer = std::unexpected(pork::ProverError{"cbmc timed out after 10 s (raise --silver-timeout)", true});
  FunctionFacts f = fn("f");
  f.c->value().openRounds = {"the loop at line 2", "the loop at line 9", "the recursive call at line 5"};
  run(r, {f});
  EXPECT_EQ(r.verdicts.at("usr:f").reason,
            "prover failed: cbmc timed out after 10 s; the loop at line 2, the recursive call at line 5 and 1 more "
            "run as often as the inputs say: a precondition that bounds them makes the proof smaller (SLV-16)");
}

// The proved function's own loops come first, in the order of their lines
// (141 before 158, not as text: 102 would come first).
TEST(Silver, TimeoutNamesTheProvedFunctionsLoopsFirstInLineOrder) {
  Fixture r;
  r.prover.answer = std::unexpected(pork::ProverError{"cbmc timed out after 10 s (raise --silver-timeout)", true});
  FunctionFacts f = fn("f", {"g"});
  f.c->value().openRounds = {"the loop at line 158", "the loop at line 141", "the loop at line 99"};
  FunctionFacts g = fn("g");
  g.c->value().openRounds = {"the loop at line 12"};
  run(r, {f, g});
  EXPECT_EQ(r.verdicts.at("usr:f").reason,
            "prover failed: cbmc timed out after 10 s; the loop at line 99, the loop at line 141 and 2 more run as "
            "often as the inputs say: a precondition that bounds them makes the proof smaller (SLV-16)");
}

// A callee with a postcondition is in the proof only as its contract: its
// loops do not run there and are not named.
TEST(Silver, TimeoutDoesNotNameTheLoopsOfACalleeUsedAsAContract) {
  Fixture r;
  r.prover.answer = std::unexpected(pork::ProverError{"cbmc timed out after 10 s (raise --silver-timeout)", true});
  FunctionFacts f = fn("f", {"g"});
  f.c->value().openRounds = {"the loop at line 141"};
  FunctionFacts g = fn("g");
  g.c->value().openRounds = {"the loop at line 102"};
  g.c->value().contract = "<contract g>";
  run(r, {f, g});
  EXPECT_EQ(r.verdicts.at("usr:f").reason,
            "prover failed: cbmc timed out after 10 s; the loop at line 141 runs as often as the inputs say: a "
            "precondition that bounds them makes the proof smaller (SLV-16)");
}

namespace {

// SLV-119: answers the second proof (the program with the wide prefix) on
// its own, and proves the bounded one.
class WideProver : public pork::IProver {
 public:
  pork::ProofResult wide = std::vector<ProofFailure>{};
  std::string configuration() const override { return "wide"; }
  pork::ProofResult prove(const std::string& p) override {
    if (p.starts_with("<wide>")) return wide;
    return std::vector<ProofFailure>{};
  }
};

std::map<std::string, Verdict> runWide(const pork::ProofResult& wide) {
  FunctionFacts a = fn("a");
  a.c->value().assumptions = {"std::vector size <= 16"};
  a.c->value().widePrefix = "<wide>";
  a.c->value().wideBound = 32;
  FactsMap facts{{a.usr, a}};
  std::map<std::string, Verdict> verdicts{{a.usr, Verdict::stone()}};
  WideProver prover;
  prover.wide = wide;
  pork::silver(facts, verdicts, prover);
  return verdicts;
}

}  // namespace

TEST(Silver, SecondProofErrorTakesSilverBack) {
  auto v = runWide(std::vector<ProofFailure>{{"division by zero", "x.cpp", 3, ""}});
  EXPECT_EQ(v.at("usr:a").kind, Verdict::Kind::stone);
  EXPECT_NE(v.at("usr:a").reason.find("(with inputs of up to 32 elements, above --vector-bound)"), std::string::npos);
}

TEST(Silver, SecondProofWithoutAnswerIsNoted) {
  auto v = runWide(std::unexpected(pork::ProverError{"cbmc timed out after 10 s"}));
  EXPECT_EQ(v.at("usr:a").kind, Verdict::Kind::silver);
  EXPECT_EQ(v.at("usr:a").proverNote, "no answer with inputs of up to 32 elements, above --vector-bound");
}

TEST(Silver, SecondProofStoppedByModelBoundIsNoted) {
  auto v = runWide(std::vector<ProofFailure>{{std::string(pork::kLoopBoundFailure) + "64 rounds", "x.cpp", 3, ""}});
  EXPECT_EQ(v.at("usr:a").kind, Verdict::Kind::silver);
  EXPECT_EQ(v.at("usr:a").proverNote,
            "checked only to a model bound with inputs of up to 32 elements, above --vector-bound");
}

// a bounded proof carries --vector-bound into the verdict; one that
// covers every input does not.
TEST(Silver, BoundedProofCarriesTheBoundIntoTheVerdict) {
  FunctionFacts a = fn("a");
  a.c->value().assumptions = {"std::vector size <= 16"};
  a.c->value().harnessBounded = true;
  a.c->value().sizeBound = 16;
  FunctionFacts b = fn("b");
  FactsMap facts{{a.usr, a}, {b.usr, b}};
  std::map<std::string, Verdict> verdicts{{a.usr, Verdict::stone()}, {b.usr, Verdict::stone()}};
  WideProver prover;
  pork::silver(facts, verdicts, prover);
  EXPECT_EQ(verdicts.at("usr:a").kind, Verdict::Kind::silver);
  EXPECT_EQ(verdicts.at("usr:a").sizeBound, 16u);
  EXPECT_EQ(verdicts.at("usr:b").kind, Verdict::Kind::silver);
  EXPECT_EQ(verdicts.at("usr:b").sizeBound, 0u);
}

namespace {

// SLV-130: answers the proof in model B (and the second proof) on their own,
// and proves the bounded one.
// SLV-133: the proof fails with a division; a tried precondition answers
// from `tips` (by the condition), or proves nothing when it is not there.
class TipProver : public pork::IProver {
 public:
  std::string failure = "division by zero in total / parts";
  std::string second = "overflow";  // the other finding
  std::map<std::string, pork::ProofResult> tips;
  std::set<std::string> satisfiable;  // conditions the preconditions allow
  std::vector<std::string> tried;
  std::string configuration() const override { return "tip"; }
  pork::ProofResult prove(const std::string& p) override {
    static const std::string kTry = "#define PORK_TRY_PRE (";
    if (p.ends_with("<sat>")) {  // the precondition self-test, with a tip or not
      bool tip = p.starts_with(kTry);
      std::string cond = tip ? p.substr(kTry.size(), p.find(")\n") - kTry.size()) : "";
      if (!tip || satisfiable.contains(cond)) return std::vector<ProofFailure>{{pork::kSatisfiableMarker, "x.cpp", 1, ""}};
      return std::vector<ProofFailure>{};
    }
    if (p.starts_with(kTry)) {
      std::string cond = p.substr(kTry.size(), p.find(")\n") - kTry.size());
      tried.push_back(cond);
      auto it = tips.find(cond);
      return it != tips.end() ? it->second : std::vector<ProofFailure>{{"still", "/src/x.cpp", 2, ""}};
    }
    return std::vector<ProofFailure>{{failure, "/src/x.cpp", 2, ""}, {second, "/src/x.cpp", 2, ""}};
  }
};

std::string tipReason(TipProver& prover, std::vector<std::string> divisors = {"parts"}, bool pre = false,
                      std::vector<pork::CFunction::WrapBound> wraps = {}) {
  FactsMap facts;
  FunctionFacts a = fn("a");
  a.c->value().divisors = std::move(divisors);
  a.c->value().wraps = std::move(wraps);
  if (pre) a.c->value().satisfiable = "<sat>";
  facts.emplace(a.usr, a);
  std::map<std::string, Verdict> verdicts{{a.usr, Verdict::stone()}};
  pork::silver(facts, verdicts, prover);
  return verdicts.at(a.usr).reason;
}

TEST(Silver, DivisionTipsTheWeakestPreconditionThatProves) {
  TipProver p;
  p.tips = {{"parts != 0", std::vector<ProofFailure>{}}, {"parts > 0", std::vector<ProofFailure>{}}};
  EXPECT_EQ(tipReason(p), "division by zero in total / parts at x.cpp:2 (+1 more) (with PORK_PRE(parts != 0) the proof holds)");
  TipProver q;
  q.tips = {{"parts > 0", std::vector<ProofFailure>{}}};
  EXPECT_EQ(tipReason(q), "division by zero in total / parts at x.cpp:2 (+1 more) (with PORK_PRE(parts > 0) the proof holds)");
}

TEST(Silver, NoDivisionTipWhenNoPreconditionProves) {
  TipProver p;
  p.tips = {{"parts > 0", std::unexpected(pork::ProverError{"no answer"})}};
  EXPECT_EQ(tipReason(p), "division by zero in total / parts at x.cpp:2 (+1 more)");
  EXPECT_EQ(p.tried, (std::vector<std::string>{"parts != 0", "parts > 0"}));
}

TEST(Silver, DivisionTipForEveryDivisorAndEitherProver) {
  TipProver p;
  p.failure = "arithmetic overflow on signed /";  // esbmc's words
  p.tips = {{"a > 0 && b > 0", std::vector<ProofFailure>{}}};
  EXPECT_EQ(tipReason(p, {"a", "b"}),
            "arithmetic overflow on signed / at x.cpp:2 (+1 more) (with PORK_PRE(a > 0 && b > 0) the proof holds)");
  EXPECT_EQ(p.tried, (std::vector<std::string>{"a != 0 && b != 0", "a > 0 && b > 0", "a != -1 && b != -1"}));
}

TEST(Silver, NoDivisionTipThatContradictsThePreconditions) {
  // PORK_PRE(parts < 1): parts > 0 proves the division only because no
  // input is left. The self-test with it assumed finds no input: no tip.
  TipProver p;
  p.tips = {{"parts > 0", std::vector<ProofFailure>{}}};
  EXPECT_EQ(tipReason(p, {"parts"}, true), "division by zero in total / parts at x.cpp:2 (+1 more)");
  TipProver q;
  q.tips = {{"parts > 0", std::vector<ProofFailure>{}}};
  q.satisfiable = {"parts > 0"};
  EXPECT_EQ(tipReason(q, {"parts"}, true),
            "division by zero in total / parts at x.cpp:2 (+1 more) (with PORK_PRE(parts > 0) the proof holds)");
}

// SLV-136: a precondition `k + 4 <= n` that wraps around, tried in the
// form that does not, whatever the finding.
const pork::CFunction::WrapBound kWrap{"(k <= n && n - k >= 4ul)", "k <= n && n - k >= 4", "k + 4 <= n"};

TEST(Silver, WrapTipNamesTheFormThatDoesNotWrap) {
  TipProver p;
  p.failure = "precondition of 'std::span::operator[]': index < size()";
  p.tips = {{kWrap.cond, std::vector<ProofFailure>{}}};
  EXPECT_EQ(tipReason(p, {}, false, {kWrap}),
            "precondition of 'std::span::operator[]': index < size() at x.cpp:2 (+1 more) (with PORK_PRE(k <= n && "
            "n - k >= 4) in place of k + 4 <= n, which wraps around, the proof holds)");
  EXPECT_EQ(p.tried, (std::vector<std::string>{kWrap.cond}));
}

TEST(Silver, NoWrapTipWhenTheProofStillFailsOrNoInputIsLeft) {
  TipProver p;
  p.failure = "precondition of 'std::span::operator[]': index < size()";
  EXPECT_EQ(tipReason(p, {}, false, {kWrap}), "precondition of 'std::span::operator[]': index < size() at x.cpp:2 (+1 more)");
  TipProver q;
  q.failure = p.failure;
  q.tips = {{kWrap.cond, std::vector<ProofFailure>{}}};
  EXPECT_EQ(tipReason(q, {}, true, {kWrap}), "precondition of 'std::span::operator[]': index < size() at x.cpp:2 (+1 more)");
}

TEST(Silver, WrapTipAndDivisionTipAreTriedApart) {
  // Two parts at once; and a division tip beside it, each with its own text.
  const pork::CFunction::WrapBound other{"(a < b && b - a > c)", "a < b && b - a > c", "a + c < b"};
  TipProver p;
  p.tips = {{kWrap.cond + " && " + other.cond, std::vector<ProofFailure>{}}, {"parts > 0", std::vector<ProofFailure>{}}};
  EXPECT_EQ(tipReason(p, {"parts"}, false, {kWrap, other}),
            "division by zero in total / parts at x.cpp:2 (+1 more) (with PORK_PRE(k <= n && n - k >= 4 && a < b && "
            "b - a > c) in place of k + 4 <= n && a + c < b, which wraps around, the proof holds) (with "
            "PORK_PRE(parts > 0) the proof holds)");
}

TEST(Silver, DivisionTipRulesOutMinusOneWhenNothingPositiveIsLeft) {
  // PORK_PRE(parts < 0): zero is ruled out, only INT_MIN / -1 is left, in
  // cbmc's words and esbmc's; parts > 0 would leave no input.
  for (const char* words : {"arithmetic overflow on signed division in total / parts",
                            "result of signed mod is not representable in total % parts",
                            "arithmetic overflow on modulus"}) {
    TipProver p;
    p.failure = words;
    p.tips = {{"parts > 0", std::vector<ProofFailure>{}}, {"parts != -1", std::vector<ProofFailure>{}}};
    p.satisfiable = {"parts != 0", "parts != -1"};
    EXPECT_EQ(tipReason(p, {"parts"}, true),
              std::string(words) + " at x.cpp:2 (+1 more) (with PORK_PRE(parts != -1) the proof holds)");
    EXPECT_EQ(p.tried, (std::vector<std::string>{"parts != 0", "parts > 0", "parts != -1"}));
  }
  // PORK_PRE(parts < 1): zero may still come, so it is ruled out too.
  TipProver q;
  q.failure = "division by zero in total % parts";
  q.second = "result of signed mod is not representable in total % parts";
  q.tips = {{"parts > 0", std::vector<ProofFailure>{}}, {"parts != 0 && parts != -1", std::vector<ProofFailure>{}}};
  q.satisfiable = {"parts != 0", "parts != 0 && parts != -1"};
  EXPECT_EQ(tipReason(q, {"parts"}, true),
            "division by zero in total % parts at x.cpp:2 (+1 more) (with PORK_PRE(parts != 0 && parts != -1) the proof holds)");
  // No overflow among the findings (an unsigned divisor): no third try.
  TipProver r;
  EXPECT_EQ(tipReason(r), "division by zero in total / parts at x.cpp:2 (+1 more)");
  EXPECT_EQ(r.tried, (std::vector<std::string>{"parts != 0", "parts > 0"}));
}

namespace {

// SLV-143: a's proof fails with b as its contract; with b's body in its
// place it answers `body`.
class BodyProver : public pork::IProver {
 public:
  pork::ProofResult body = std::vector<ProofFailure>{};
  std::vector<std::string> programs;
  std::string configuration() const override { return "body"; }
  pork::ProofResult prove(const std::string& p) override {
    programs.push_back(p);
    if (p.find("<entry a>") == std::string::npos) return std::vector<ProofFailure>{};
    if (p.find("<contract b>") != std::string::npos)
      return std::vector<ProofFailure>{{"precondition of 'c'", "/src/x.cpp", 2, ""}};
    return body;
  }
};

std::string bodyReason(BodyProver& prover) {
  FunctionFacts a = fn("a", {"b"});
  FunctionFacts b = fn("b");
  (*b.c)->contract = "<contract b>";
  FactsMap facts{{a.usr, a}, {b.usr, b}};
  std::map<std::string, Verdict> verdicts{{a.usr, Verdict::stone()}, {b.usr, Verdict::stone()}};
  pork::silver(facts, verdicts, prover);
  EXPECT_EQ(verdicts.at(b.usr).kind, Verdict::Kind::silver);
  return verdicts.at(a.usr).reason;
}

}  // namespace

TEST(Silver, PostTipWhenTheCalleesBodyProves) {
  BodyProver p;
  EXPECT_EQ(bodyReason(p),
            "precondition of 'c' at x.cpp:2 (with the body of 'b' in place of its contract the proof holds: its "
            "postcondition says too little)");
  // the try is a's program with b's body where its contract was
  EXPECT_TRUE(std::ranges::any_of(p.programs, [](const std::string& s) {
    return s.find("<entry a>") != std::string::npos && s.find("<def b>") != std::string::npos &&
           s.find("<contract b>") == std::string::npos;
  }));
}

TEST(Silver, NoPostTipWhenTheBodyDoesNotProveEither) {
  BodyProver p;
  p.body = std::vector<ProofFailure>{{"precondition of 'c'", "/src/x.cpp", 2, ""}};
  EXPECT_EQ(bodyReason(p), "precondition of 'c' at x.cpp:2");
  BodyProver q;
  q.body = std::unexpected(pork::ProverError{"does not compile"});
  EXPECT_EQ(bodyReason(q), "precondition of 'c' at x.cpp:2");
}

TEST(Silver, NoDivisionTipWithoutDivisorsOrDivision) {
  TipProver p;
  p.tips = {{"parts != 0", std::vector<ProofFailure>{}}};
  EXPECT_EQ(tipReason(p, {}), "division by zero in total / parts at x.cpp:2 (+1 more)");
  TipProver q;
  q.failure = "arithmetic overflow on signed + in a + b";
  q.tips = {{"parts != 0", std::vector<ProofFailure>{}}};
  EXPECT_EQ(tipReason(q), "arithmetic overflow on signed + in a + b at x.cpp:2 (+1 more)");
  EXPECT_TRUE(p.tried.empty());
  EXPECT_TRUE(q.tried.empty());
}

class ModelBProver : public pork::IProver {
 public:
  pork::ProofResult modelB = std::vector<ProofFailure>{};
  pork::ProofResult wide = std::vector<ProofFailure>{};
  unsigned modelBRuns = 0;
  std::string configuration() const override { return "model b"; }
  pork::ProofResult prove(const std::string& p) override {
    if (p.starts_with("#define PORK_VECTOR_B\n")) {
      ++modelBRuns;
      return modelB;
    }
    if (p.starts_with("<wide>")) return wide;
    return std::vector<ProofFailure>{};
  }
};

struct ModelBRun {
  std::map<std::string, Verdict> verdicts;
  unsigned modelBRuns = 0;
};

ModelBRun runModelB(const pork::ProofResult& modelB, bool fits = true, bool otherBound = false) {
  FunctionFacts a = fn("a");
  a.c->value().assumptions = {"std::vector size <= 16"};
  a.c->value().harnessBounded = true;
  a.c->value().sizeBound = 16;
  a.c->value().widePrefix = "<wide>";
  a.c->value().wideBound = 32;
  a.c->value().vectorB = fits;
  a.c->value().boundedB = otherBound;
  FactsMap facts{{a.usr, a}};
  ModelBRun out;
  out.verdicts = {{a.usr, Verdict::stone()}};
  ModelBProver prover;
  prover.modelB = modelB;
  // an error in the second proof shows whether it ran
  prover.wide = std::vector<ProofFailure>{{"division by zero", "x.cpp", 9, ""}};
  pork::silver(facts, out.verdicts, prover);
  out.modelBRuns = prover.modelBRuns;
  return out;
}

}  // namespace

TEST(Silver, ModelBProofRemovesTheBound) {
  auto r = runModelB(std::vector<ProofFailure>{});
  const Verdict& v = r.verdicts.at("usr:a");
  EXPECT_EQ(r.modelBRuns, 1u);
  EXPECT_EQ(v.kind, Verdict::Kind::silver);
  EXPECT_EQ(v.sizeBound, 0u);
  EXPECT_TRUE(v.assumptions.contains("std::vector size <= PTRDIFF_MAX / element size"));
  EXPECT_FALSE(v.assumptions.contains("std::vector size <= 16"));
}

TEST(Silver, ModelBKeepsAnotherBound) {
  auto r = runModelB(std::vector<ProofFailure>{}, true, true);
  const Verdict& v = r.verdicts.at("usr:a");
  // no proof in model B; the second proof runs, and its error takes the verdict back
  EXPECT_EQ(r.modelBRuns, 0u);
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_NE(v.reason.find("above --vector-bound"), std::string::npos);
}

TEST(Silver, ModelBErrorTakesSilverBack) {
  auto r = runModelB(std::vector<ProofFailure>{{"arithmetic overflow on signed -", "x.cpp", 4, ""}});
  const Verdict& v = r.verdicts.at("usr:a");
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_NE(v.reason.find("(with a std::vector of any size)"), std::string::npos);
}

TEST(Silver, ModelBFindingOfTheModelLeavesTheVerdict) {
  for (const std::string& d : {std::string(pork::kLoopBoundFailure) + "64 steps (raise --unwind)",
                               std::string("pork: an operation of model A in model B")}) {
    auto r = runModelB(std::vector<ProofFailure>{{d, "x.cpp", 4, ""}});
    const Verdict& v = r.verdicts.at("usr:a");
    // the bounded verdict stands, and the second proof runs as before
    EXPECT_EQ(v.kind, Verdict::Kind::stone) << d;
    EXPECT_NE(v.reason.find("above --vector-bound"), std::string::npos) << d;
  }
}

namespace {

// SLV-130: b (with a contract) loops over its whole vector, and model B
// stops at the loop bound, so b stays silver up to 16 elements. a relies
// on b's contract, which model B assumes: a holds for no more than b.
class BoundedCalleeProver : public pork::IProver {
 public:
  std::string configuration() const override { return "bounded callee"; }
  pork::ProofResult prove(const std::string& p) override {
    if (p.starts_with("#define PORK_VECTOR_B\n") && p.find("<entry b>") != std::string::npos)
      return std::vector<ProofFailure>{{std::string(pork::kLoopBoundFailure) + "64 steps (raise --unwind)", "x.cpp", 3, ""}};
    return std::vector<ProofFailure>{};
  }
};

std::map<std::string, Verdict> runBoundedCallee() {
  FunctionFacts a = fn("a", {"b"});
  FunctionFacts b = withPost(fn("b"));
  for (FunctionFacts* f : {&a, &b}) {
    f->c->value().assumptions = {"std::vector size <= 16"};
    f->c->value().harnessBounded = true;
    f->c->value().sizeBound = 16;
    f->c->value().vectorB = true;
  }
  FactsMap facts{{a.usr, a}, {b.usr, b}};
  std::map<std::string, Verdict> verdicts{{a.usr, Verdict::stone()}, {b.usr, Verdict::stone()}};
  BoundedCalleeProver prover;
  pork::silver(facts, verdicts, prover);
  return verdicts;
}

}  // namespace

TEST(Silver, ModelBKeepsTheBoundOfAContract) {
  auto v = runBoundedCallee();
  EXPECT_EQ(v.at("usr:b").kind, Verdict::Kind::silver);
  EXPECT_EQ(v.at("usr:b").sizeBound, 16u);
  // model B proved a for every size, assuming b's contract: a keeps model A's bound
  EXPECT_EQ(v.at("usr:a").kind, Verdict::Kind::silver);
  EXPECT_EQ(v.at("usr:a").sizeBound, 16u);
  EXPECT_TRUE(v.at("usr:a").assumptions.contains("std::vector size <= 16"));
  EXPECT_FALSE(v.at("usr:a").assumptions.contains("std::vector size <= PTRDIFF_MAX / element size"));
}

TEST(Silver, ModelBOnlyWhenEveryPartFits) {
  auto r = runModelB(std::vector<ProofFailure>{}, false);
  EXPECT_EQ(r.modelBRuns, 0u);
}

namespace {

// SLV-130: model A proves the function but never reaches its second
// statement (a branch on size() >= 64); model B answers from its own proof
// and reachability program.
class UnreachedInAProver : public pork::IProver {
 public:
  pork::ProofResult modelB = std::vector<ProofFailure>{};
  std::vector<std::size_t> reachedInB = {0, 1};
  unsigned modelBRuns = 0;
  std::string configuration() const override { return "unreached in a"; }
  pork::ProofResult prove(const std::string& p) override {
    bool reach = p.starts_with("#define PORK_REACH_");
    if (p.find("#define PORK_VECTOR_B\n") != std::string::npos) {
      ++modelBRuns;
      if (!reach) return modelB;
      return markers(reachedInB);
    }
    return reach ? markers({0}) : std::vector<ProofFailure>{};
  }
  static std::vector<ProofFailure> markers(const std::vector<std::size_t>& ids) {
    std::vector<ProofFailure> out;
    for (std::size_t k : ids) out.push_back({std::string(pork::kReachMarker) + " c_a " + std::to_string(k), "x.cpp", 3, ""});
    return out;
  }
};

Verdict runUnreachedInA(UnreachedInAProver& prover, bool fits = true) {
  FunctionFacts a = fn("a");
  a.c->value().assumptions = {"std::vector size <= 16"};
  a.c->value().harnessBounded = true;
  a.c->value().bounded = true;
  a.c->value().sizeBound = 16;
  a.c->value().vectorB = fits;
  a.c->value().reach = {{2, 1, false}, {3, 1, false}};
  FactsMap facts{{a.usr, a}};
  std::map<std::string, Verdict> verdicts{{a.usr, Verdict::stone()}};
  pork::silver(facts, verdicts, prover);
  return verdicts.at(a.usr);
}

}  // namespace

namespace {

// SLV-52: a line that an invariant inside an input rules out is reached
// when the reachability program leaves that invariant out.
class FreeInsideProver : public pork::IProver {
 public:
  std::vector<std::size_t> reachedFree = {0, 1};
  unsigned freeRuns = 0;
  std::string configuration() const override { return "free inside"; }
  pork::ProofResult prove(const std::string& p) override {
    if (!p.starts_with("#define PORK_REACH_")) return std::vector<ProofFailure>{};
    if (p.find("#define PORK_FREE_INSIDE 1\n") == std::string::npos) return markers({0});
    ++freeRuns;
    return markers(reachedFree);
  }
  static std::vector<ProofFailure> markers(const std::vector<std::size_t>& ids) {
    std::vector<ProofFailure> out;
    for (std::size_t k : ids) out.push_back({std::string(pork::kReachMarker) + " c_a " + std::to_string(k), "x.cpp", 3, ""});
    return out;
  }
};

Verdict runFreeInside(FreeInsideProver& prover, bool inside = true) {
  FunctionFacts a = fn("a");
  a.c->value().assumptions = {"std::vector size <= 16"};
  a.c->value().harnessBounded = true;
  a.c->value().bounded = true;
  a.c->value().sizeBound = 16;
  a.c->value().reach = {{2, 1, false}, {3, 1, false}};
  if (inside) {
    a.c->value().insideInvariants = {"the invariant of 'P' inside 'ps'"};
    a.c->value().entry = "#ifndef PORK_FREE_INSIDE\n<assume>\n#endif\n<entry a>";
  }
  FactsMap facts{{a.usr, a}};
  std::map<std::string, Verdict> verdicts{{a.usr, Verdict::stone()}};
  pork::silver(facts, verdicts, prover);
  return verdicts.at(a.usr);
}

}  // namespace

TEST(Silver, AnInvariantInsideThatRulesALineOutIsNamed) {
  FreeInsideProver p;
  Verdict v = runFreeInside(p);
  EXPECT_EQ(p.freeRuns, 1u);
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_EQ(v.reason,
            "line 3 is never reached in the proof: within the model's bounds only inputs that break the invariant of "
            "'P' inside 'ps' reach it; if the check only repeats an invariant it can be removed, otherwise more "
            "elements (--vector-bound) may reach it (SLV-52)");
  // not reached without the invariant either: the bound may be the reason
  FreeInsideProver q;
  q.reachedFree = {0};
  v = runFreeInside(q);
  EXPECT_EQ(q.freeRuns, 1u);
  EXPECT_TRUE(v.reason.ends_with("(--vector-bound, --unwind) or is dead code")) << v.reason;
  // no invariant inside the inputs: no second run
  FreeInsideProver n;
  v = runFreeInside(n, false);
  EXPECT_EQ(n.freeRuns, 0u);
  EXPECT_TRUE(v.reason.ends_with("(--vector-bound, --unwind) or is dead code")) << v.reason;
}

namespace {

// The reachability program reaches the markers `hit` (ids in reach).
class ReachedProver : public pork::IProver {
 public:
  std::vector<std::size_t> hit;
  std::string configuration() const override { return "reached"; }
  pork::ProofResult prove(const std::string& p) override {
    if (!p.starts_with("#define PORK_REACH_")) return std::vector<ProofFailure>{};
    std::vector<ProofFailure> out;
    for (std::size_t k : hit) out.push_back({std::string(pork::kReachMarker) + " c_a " + std::to_string(k), "x.cpp", 3, ""});
    return out;
  }
};

Verdict runReached(std::vector<pork::ReachPoint> reach, std::vector<std::size_t> hit) {
  ReachedProver prover;
  prover.hit = std::move(hit);
  FunctionFacts a = fn("a");
  a.c->value().reach = std::move(reach);
  FactsMap facts{{a.usr, a}};
  std::map<std::string, Verdict> verdicts{{a.usr, Verdict::stone()}};
  pork::silver(facts, verdicts, prover);
  return verdicts.at(a.usr);
}

}  // namespace

// A statement of a generic lambda has a marker in each instantiation at one
// place (std::visit: `if constexpr` at line 3 in both, the int branch at
// line 3 reached, the double branch at line 4 not): the line named is one
// no instantiation reaches. Each marker still has to be reached.
TEST(Silver, AnUnreachedLineIsOneNoInstantiationReaches) {
  Verdict v = runReached({{3, 5, false}, {3, 5, false}, {4, 7, false}}, {0});
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_EQ(v.reason,
            "line 4 is never reached in the proof: it needs more than the model's bounds (--vector-bound, --unwind) "
            "or is dead code");
  // only the place another instantiation reaches is left
  v = runReached({{3, 5, false}, {3, 5, false}, {4, 7, false}}, {0, 2});
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_EQ(v.reason,
            "line 3 is never reached in the proof: it needs more than the model's bounds (--vector-bound, --unwind) "
            "or is dead code (in one instantiation of its template or generic lambda)");
  // every marker reached: silver
  v = runReached({{3, 5, false}, {3, 5, false}, {4, 7, false}}, {0, 1, 2});
  EXPECT_EQ(v.kind, Verdict::Kind::silver) << v.reason;
}

TEST(Silver, ModelBDecidesALineModelANeverReaches) {
  // reached and proved in model B: silver for every size
  UnreachedInAProver p;
  Verdict v = runUnreachedInA(p);
  EXPECT_EQ(p.modelBRuns, 2u);
  EXPECT_EQ(v.kind, Verdict::Kind::silver) << v.reason;
  EXPECT_EQ(v.sizeBound, 0u);
  EXPECT_TRUE(v.assumptions.contains("std::vector size <= PTRDIFF_MAX / element size"));
  // an error there is the reason
  UnreachedInAProver q;
  q.modelB = std::vector<ProofFailure>{{"division by zero in 7 / zero", "x.cpp", 3, ""}};
  v = runUnreachedInA(q);
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_EQ(v.reason, "division by zero in 7 / zero at x.cpp:3 (with a std::vector of any size)");
  // still not reached in model B: the reason of model A stands
  UnreachedInAProver r;
  r.reachedInB = {0};
  v = runUnreachedInA(r);
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_TRUE(v.reason.starts_with("line 3 is never reached in the proof")) << v.reason;
  // model B does not fit: not tried
  UnreachedInAProver n;
  v = runUnreachedInA(n, false);
  EXPECT_EQ(n.modelBRuns, 0u);
  EXPECT_TRUE(v.reason.starts_with("line 3 is never reached in the proof")) << v.reason;
}

namespace {

// SLV-130: preconditions that need more elements than model A holds
// (s.size() >= 54): the self-test fails to find them satisfiable there.
class UnsatisfiableInAProver : public pork::IProver {
 public:
  std::vector<ProofFailure> selfB{{pork::kSatisfiableMarker, "x.cpp", 1, ""}};
  pork::ProofResult modelB = std::vector<ProofFailure>{};
  unsigned modelBRuns = 0;
  std::string configuration() const override { return "unsatisfiable in a"; }
  pork::ProofResult prove(const std::string& p) override {
    bool b = p.find("#define PORK_VECTOR_B\n") != std::string::npos;
    modelBRuns += b ? 1 : 0;
    if (p.find("<sat>") != std::string::npos) return b ? selfB : std::vector<ProofFailure>{};
    if (p.starts_with("#define PORK_REACH_") || p.find("\n#define PORK_REACH_") != std::string::npos)
      return UnreachedInAProver::markers({0, 1});
    return b ? modelB : std::vector<ProofFailure>{};
  }
};

Verdict runUnsatisfiableInA(UnsatisfiableInAProver& prover, bool fits = true, bool bounded = true) {
  FunctionFacts a = fn("a");
  a.c->value().assumptions = {"std::vector size <= 16"};
  a.c->value().harnessBounded = bounded;
  a.c->value().bounded = bounded;
  a.c->value().sizeBound = bounded ? 16 : 0;
  a.c->value().vectorB = fits;
  a.c->value().satisfiable = "<sat>";
  a.c->value().reach = {{2, 1, false}, {3, 1, false}};
  FactsMap facts{{a.usr, a}};
  std::map<std::string, Verdict> verdicts{{a.usr, Verdict::stone()}};
  pork::silver(facts, verdicts, prover);
  return verdicts.at(a.usr);
}

}  // namespace

TEST(Silver, ModelBDecidesPreconditionsModelACannotHold) {
  // satisfiable and proved in model B: silver for every size
  UnsatisfiableInAProver p;
  Verdict v = runUnsatisfiableInA(p);
  EXPECT_EQ(p.modelBRuns, 3u);
  EXPECT_EQ(v.kind, Verdict::Kind::silver) << v.reason;
  EXPECT_EQ(v.sizeBound, 0u);
  EXPECT_TRUE(v.assumptions.contains("std::vector size <= PTRDIFF_MAX / element size"));
  // an error there is the reason
  UnsatisfiableInAProver q;
  q.modelB = std::vector<ProofFailure>{{"division by zero in 7 / zero", "x.cpp", 3, ""}};
  v = runUnsatisfiableInA(q);
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_EQ(v.reason, "division by zero in 7 / zero at x.cpp:3 (with a std::vector of any size)");
  // not satisfiable in model B either: they contradict each other
  UnsatisfiableInAProver r;
  r.selfB.clear();
  v = runUnsatisfiableInA(r);
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_TRUE(v.reason.starts_with("preconditions can never hold")) << v.reason;
  // model B ran out of iterations before it could decide
  UnsatisfiableInAProver cut;
  cut.selfB = {{pork::loopBoundFailure(32), "x.cpp", 2, ""}};
  v = runUnsatisfiableInA(cut);
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_EQ(v.reason, pork::loopBoundFailure(32) + " at x.cpp:2");
  // model B does not fit: the reason names the bound
  UnsatisfiableInAProver n;
  v = runUnsatisfiableInA(n, false);
  EXPECT_EQ(n.modelBRuns, 0u);
  EXPECT_TRUE(v.reason.starts_with("preconditions cannot hold within the model's bounds (--vector-bound 16)"))
      << v.reason;
  // no bound in the model: they contradict each other
  UnsatisfiableInAProver u;
  v = runUnsatisfiableInA(u, true, false);
  EXPECT_EQ(u.modelBRuns, 0u);
  EXPECT_TRUE(v.reason.starts_with("preconditions can never hold")) << v.reason;
}

TEST(Silver, SecondProofThatHoldsAddsNothing) {
  auto v = runWide(std::vector<ProofFailure>{});
  EXPECT_EQ(v.at("usr:a").kind, Verdict::Kind::silver);
  EXPECT_TRUE(v.at("usr:a").proverNote.empty());
}

// Induction can invent a state that the concrete loop never reaches.
TEST(Silver, OnlyTheUnrolledRetryCanConfirmAnInductionFinding) {
  class Retry final : public FakeProver {
   public:
    pork::ProofResult prove(const std::string& p) override {
      if (p.starts_with("#define PORK_UNROLL 1\n")) return answer;
      return std::vector<ProofFailure>{{"precondition of 'accept'", "digits.cpp", 4, ""}};
    }
  } prover;
  auto check = [&](pork::ProofResult retry) {
    prover.answer = std::move(retry);
    auto a = fn("a");
    (*a.c)->unrolled = true;
    FactsMap facts{{a.usr, a}};
    std::map<std::string, Verdict> verdicts{{a.usr, Verdict::stone()}};
    pork::silver(facts, verdicts, prover);
    return verdicts.at(a.usr);
  };
  auto timeout = check(std::unexpected(pork::ProverError{"cbmc timed out after 2 s", true}));
  EXPECT_EQ(timeout.kind, Verdict::Kind::stone);
  EXPECT_EQ(timeout.reason, "prover failed: cbmc timed out after 2 s");
  EXPECT_TRUE(timeout.limitHit);
  EXPECT_TRUE(timeout.findings.empty());

  auto bound = check(std::vector<ProofFailure>{{pork::loopBoundFailure(4), "digits.cpp", 9, ""}});
  EXPECT_EQ(bound.kind, Verdict::Kind::stone);
  EXPECT_EQ(bound.findings, (std::vector<std::string>{"digits.cpp:9: " + pork::loopBoundFailure(4)}));

  auto error = check(std::vector<ProofFailure>{{"division by zero", "digits.cpp", 12, ""}});
  EXPECT_EQ(error.kind, Verdict::Kind::stone);
  EXPECT_EQ(error.reason, "division by zero at digits.cpp:12");
  EXPECT_EQ(check(std::vector<ProofFailure>{}).kind, Verdict::Kind::silver);
}

// SLV-125: the unrolled retry of a reachability program keeps the
// `#define PORK_REACH_` lines first (the provers know the program by them).
TEST(Silver, UnrolledRetryKeepsReachPrefix) {
  Fixture r;
  r.prover.answer = std::vector<ProofFailure>{{"overflow in a + b", "/src/x.cpp", 7, ""}};
  FunctionFacts a = fn("a");
  (*a.c)->unrolled = true;
  (*a.c)->unrolledInCallers = true;
  (*a.c)->reach = {{3, 1, false}};
  run(r, {a});
  bool found = false;
  for (const std::string& p : r.prover.programs)
    if (p.find("PORK_UNROLL") != std::string::npos && p.find("PORK_REACH_") != std::string::npos) {
      found = true;
      EXPECT_TRUE(p.starts_with("#define PORK_REACH_c_a 1\n#define PORK_UNROLL 1\n")) << p;
    }
  EXPECT_TRUE(found);
}

// SLV-125: a failed proof with induction loops in a called function is made
// again with those unrolled and the root's kept, then (the root has loops of
// its own) with everything unrolled.
TEST(Silver, CalleesUnrolledBeforeAllUnrolled) {
  Fixture r;
  r.prover.answer = std::vector<ProofFailure>{{"overflow in a + b", "/src/x.cpp", 7, ""}};
  FunctionFacts a = fn("a", {"b"});
  FunctionFacts b = fn("b");
  (*a.c)->unrolled = true;
  (*a.c)->unrolledInCallers = true;
  (*b.c)->unrolled = true;
  (*b.c)->unrolledInCallers = true;
  run(r, {a, b});
  std::vector<std::string> mine;
  for (const std::string& p : r.prover.programs)
    if (p.find("<entry a>") != std::string::npos) mine.push_back(p);
  ASSERT_EQ(mine.size(), 3u);
  EXPECT_TRUE(mine[1].starts_with("#define PORK_CALLEES_UNROLLED 1\n#define PORK_ROOT_c_a 1\n")) << mine[1];
  EXPECT_TRUE(mine[2].starts_with("#define PORK_UNROLL 1\n")) << mine[2];
}

// Without loops of its own the root's proof with the callees unrolled is the
// unrolled program: no third proof.
TEST(Silver, CalleesUnrolledIsTheUnrolledProofWithoutRootLoops) {
  Fixture r;
  r.prover.answer = std::vector<ProofFailure>{{"overflow in a + b", "/src/x.cpp", 7, ""}};
  FunctionFacts a = fn("a", {"b"});
  FunctionFacts b = fn("b");
  (*b.c)->unrolled = true;
  (*b.c)->unrolledInCallers = true;
  run(r, {a, b});
  std::vector<std::string> mine;
  for (const std::string& p : r.prover.programs)
    if (p.find("<entry a>") != std::string::npos) mine.push_back(p);
  ASSERT_EQ(mine.size(), 2u);
  EXPECT_TRUE(mine[1].starts_with("#define PORK_CALLEES_UNROLLED 1\n")) << mine[1];
}

namespace {

// SLV-150: a prover that gives no answer and lists the program's checks.
class ListingProver : public pork::IProver {
 public:
  pork::ProofResult answer = std::unexpected(pork::ProverError{"cbmc timed out after 10 s", true});
  std::optional<std::vector<pork::ProgramCheck>> listed = std::vector<pork::ProgramCheck>{
      {"overflow", "arithmetic overflow on signed + in a + b", 7, "c_a"},
      {"index", "array 'a' upper bound", 5, "c_a__entry"},
      {"overflow", "arithmetic overflow on signed * in a * b", 9, "c_a"},
      {"division by zero", "division by zero in x / y", 3, "c_b"}};
  std::vector<std::string> asked;
  std::string configuration() const override { return "listing"; }
  pork::ProofResult prove(const std::string&) override { return answer; }
  std::optional<std::vector<pork::ProgramCheck>> checks(const std::string& program) override {
    asked.push_back(program);
    return listed;
  }
};

std::map<std::string, Verdict> runListing(ListingProver& prover, std::initializer_list<FunctionFacts> fs) {
  FactsMap facts;
  std::map<std::string, Verdict> verdicts;
  for (const auto& f : fs) {
    facts.emplace(f.usr, f);
    verdicts.emplace(f.usr, Verdict::stone());
  }
  pork::silver(facts, verdicts, prover);
  return verdicts;
}

}  // namespace

// SLV-150: no answer: the checks of the function's own code (its body and
// its entry), one per kind with its lines, in the order of their first line.
TEST(Silver, NoAnswerListsTheChecksOfTheFunctionsOwnCode) {
  ListingProver prover;
  auto verdicts = runListing(prover, {fn("a")});
  const Verdict& v = verdicts.at("usr:a");
  EXPECT_EQ(pork::notSilverKind(v.reason), "no answer");
  EXPECT_EQ(v.unchecked, (std::vector<std::string>{"index (line 5)", "overflow (lines 7, 9)"}));
  EXPECT_EQ(prover.asked, (std::vector<std::string>{"<type T><type a><proto a><def a><entry a>"}));
}

// SLV-150: a prover that cannot list the checks, and a function that is not
// translated, leave them unknown.
TEST(Silver, UncheckedIsUnknownWithoutAList) {
  ListingProver prover;
  prover.listed = std::nullopt;
  FunctionFacts b = fn("b");
  b.c = std::unexpected(std::string("pointer comparison"));
  auto verdicts = runListing(prover, {fn("a"), b});
  EXPECT_EQ(verdicts.at("usr:a").unchecked, (std::vector<std::string>{"unknown"}));
  EXPECT_EQ(pork::notSilverKind(verdicts.at("usr:b").reason), "not supported yet");
  EXPECT_EQ(verdicts.at("usr:b").unchecked, (std::vector<std::string>{"unknown"}));
}

// SLV-150: a finding is an answer, and a proof is one: nothing to list.
TEST(Silver, AnAnswerListsNothing) {
  ListingProver prover;
  prover.answer = std::vector<ProofFailure>{{"overflow in a + b", "/src/x.cpp", 7, ""}};
  auto failed = runListing(prover, {fn("a")});
  EXPECT_TRUE(failed.at("usr:a").unchecked.empty());
  prover.answer = std::vector<ProofFailure>{};
  auto proved = runListing(prover, {fn("a")});
  EXPECT_EQ(proved.at("usr:a").kind, Verdict::Kind::silver);
  EXPECT_TRUE(proved.at("usr:a").unchecked.empty());
  EXPECT_TRUE(prover.asked.empty());
}

// SLV-150: a precondition of a call names the callee; the function's own
// precondition (asserted in its body for callers, assumed in its proof)
// and a check about the model are left out.
TEST(Silver, UncheckedItemsNameTheCalleesPrecondition) {
  std::vector<pork::ProgramCheck> checks{
      {"assertion", "precondition of 'f'", 2, "c_f"},
      {"assertion", "precondition of 'std::span::operator[]': index < size()", 4, "c_f"},
      {"assertion", pork::loopBoundFailure(64), 3, "c_f"},
      {"assertion", "integer conversion out of range", 6, "c_f__l1"},
      {"assertion", "std::map::at throws std::out_of_range: no such key", 8, "c_f"},
      {"assertion", "assertion 'x > 0'", 9, "c_f"},
      {"shift", "shift distance too large", 10, "c_fg"}};
  EXPECT_EQ(pork::uncheckedItems(checks, "c_f", "f"),
            (std::vector<std::string>{"precondition of 'std::span::operator[]' (line 4)", "conversion (line 6)",
                                      "exception (line 8)", "assertion (line 9)"}));
}

// SLV-81: either prover can report its default before the local counter.
TEST(Silver, LocalLoopCounterWinsInEitherOrder) {
  for (bool reverse : {false, true}) {
    Fixture r;
    std::vector<ProofFailure> limits{{pork::loopBoundFailure(4), "/src/x.cpp", 9, "", "", true},
                                     {pork::loopBoundFailure(7), "/src/x.cpp", 9, ""}};
    if (reverse) std::reverse(limits.begin(), limits.end());
    r.prover.answer = limits;
    run(r, {fn("a")});
    const auto& v = r.verdicts.at("usr:a");
    EXPECT_EQ(v.reason, pork::loopBoundFailure(7) + " at x.cpp:9");
    EXPECT_EQ(v.findings, (std::vector<std::string>{"x.cpp:9: " + pork::loopBoundFailure(7)}));

    Fixture mixed;
    limits.push_back({"division by zero", "/src/x.cpp", 9, ""});
    limits.push_back({pork::loopBoundFailure(4), "/src/x.cpp", 10, "", "", true});
    mixed.prover.answer = limits;
    run(mixed, {fn("a")});
    EXPECT_EQ(mixed.verdicts.at("usr:a").findings,
              (std::vector<std::string>{"x.cpp:9: " + pork::loopBoundFailure(7), "x.cpp:9: division by zero",
                                        "x.cpp:10: " + pork::loopBoundFailure(4)}));
  }
}

TEST(Silver, AccumulatorRetryTimeoutDoesNotReportAnAbstractCounterexample) {
  class Retry final : public FakeProver {
   public:
    pork::ProofResult prove(const std::string& p) override {
      programs.push_back(p);
      if (p.starts_with("#define PORK_UNROLL 1\n"))
        return std::unexpected(pork::ProverError{"cbmc timed out after 2 s", true});
      return std::vector<ProofFailure>{{"postcondition of 'a'", "/src/x.cpp", 7, ""}};
    }
  } prover;
  auto a = fn("a");
  (*a.c)->unrolled = true;
  (*a.c)->accumulatorInduction = true;
  FactsMap facts{{a.usr, a}};
  std::map<std::string, Verdict> verdicts{{a.usr, Verdict::stone()}};
  pork::silver(facts, verdicts, prover);
  ASSERT_EQ(prover.programs.size(), 2u);
  EXPECT_TRUE(prover.programs[0].starts_with("#define PORK_ROOT_c_a 1\n"));
  EXPECT_EQ(verdicts.at(a.usr).reason, "prover failed: cbmc timed out after 2 s");
}

TEST(Silver, AccumulatorInductionIsConfinedToTheRoot) {
  Fixture r;
  auto b = fn("b");
  (*b.c)->unrolled = true;
  (*b.c)->accumulatorInduction = true;
  run(r, {fn("a", {"b"}), b});
  ASSERT_EQ(r.prover.programs.size(), 2u);
  for (const auto& p : r.prover.programs)
    EXPECT_EQ(p.starts_with("#define PORK_ROOT_c_b 1\n"), p.contains("<entry b>"));
}

TEST(Silver, ShortTracesOnlyReplaceTimeoutsWithCompleteCoverage) {
  class Trace final : public FakeProver {
   public:
    std::vector<std::size_t> ids;
    bool timeout = true;
    unsigned retries = 0;
    pork::ProofResult prove(const std::string& p) override {
      if (p.contains("#define PORK_SHORT_REACH 1")) {
        ++retries;
        EXPECT_TRUE(p.contains("#define PORK_REACH_c_a"));
        return UnreachedInAProver::markers(ids);
      }
      if (p.starts_with("#define PORK_REACH_"))
        return std::unexpected(pork::ProverError{"unanswered", timeout});
      return std::vector<ProofFailure>{};
    }
  } prover;
  auto check = [&]() {
    auto a = fn("a");
    (*a.c)->definition += "defined(PORK_SHORT_REACH)";
    (*a.c)->sliceB = true;
    (*a.c)->reach = {{2, 1, false}, {3, 1, false}};
    FactsMap facts{{a.usr, a}};
    std::map<std::string, Verdict> verdicts{{a.usr, Verdict::stone()}};
    pork::silver(facts, verdicts, prover);
    return verdicts.at(a.usr).kind;
  };
  prover.ids = {0, 1};
  EXPECT_EQ(check(), Verdict::Kind::silver);
  prover.ids = {0};
  EXPECT_NE(check(), Verdict::Kind::silver);
  prover.ids = {0, 2};
  EXPECT_NE(check(), Verdict::Kind::silver);
  prover.timeout = false;
  EXPECT_NE(check(), Verdict::Kind::silver);
  EXPECT_EQ(prover.retries, 3u);
}

// SLV-249: a proved declared exit is a proved clause in the verdict. The
// STN-83 assumption of its type stays; other throws are proved away.
TEST(Silver, DeclaredExitIsAProvedClauseAndKeepsItsThrowsAssumption) {
  Fixture r;
  FunctionFacts f = fn("a");
  (*f.c)->exitType = "std::runtime_error";
  (*f.c)->exitGuard = "n < 0";
  FactsMap facts;
  facts.emplace(f.usr, f);
  Verdict v = Verdict::stone();
  v.assumptions = {"throws std::runtime_error", "throws std::logic_error"};
  r.verdicts.emplace(f.usr, v);
  pork::silver(facts, r.verdicts, r.prover);
  const Verdict& out = r.verdicts.at(f.usr);
  ASSERT_EQ(out.kind, Verdict::Kind::silver);
  EXPECT_EQ(out.provedExitType, "std::runtime_error");
  EXPECT_EQ(out.provedExitGuard, "n < 0");
  ASSERT_EQ(out.assumptions.size(), 1u);
  EXPECT_EQ(out.assumptions.begin()->text, "throws std::runtime_error");
}

TEST(Silver, WithoutDeclaredExitEveryThrowsAssumptionIsProvedAway) {
  Fixture r;
  FunctionFacts f = fn("a");
  FactsMap facts;
  facts.emplace(f.usr, f);
  Verdict v = Verdict::stone();
  v.assumptions = {"throws std::runtime_error"};
  r.verdicts.emplace(f.usr, v);
  pork::silver(facts, r.verdicts, r.prover);
  EXPECT_TRUE(r.verdicts.at(f.usr).assumptions.empty());
  EXPECT_TRUE(r.verdicts.at(f.usr).provedExitType.empty());
}

// SLV-43 in the retries: a throw in a called function that a handler of
// the function catches is no error there either. Its failure sits at the
// throw, which the facts name as caught.
namespace {

const ProofFailure kCaught{"throw std::out_of_range is reachable", "/src/x.cpp", 7, ""};
const ProofFailure kPost{"postcondition r > 0", "/src/x.cpp", 9, "", "x = -1"};

FunctionFacts catching(FunctionFacts f) {
  f.caughtThrows.emplace(std::pair{std::string("/src/x.cpp"), 7u}, "thrower");
  return f;
}

ModelBRun runModelBCaught(const pork::ProofResult& modelB, const pork::ProofResult& wide) {
  FunctionFacts a = catching(fn("a"));
  a.c->value().assumptions = {"std::vector size <= 16"};
  a.c->value().harnessBounded = true;
  a.c->value().sizeBound = 16;
  a.c->value().widePrefix = "<wide>";
  a.c->value().wideBound = 32;
  a.c->value().vectorB = true;
  FactsMap facts{{a.usr, a}};
  ModelBRun out;
  out.verdicts = {{a.usr, Verdict::stone()}};
  ModelBProver prover;
  prover.modelB = modelB;
  prover.wide = wide;
  pork::silver(facts, out.verdicts, prover);
  out.modelBRuns = prover.modelBRuns;
  return out;
}

// The first proof runs out of time; a bound's witness exists; the proof
// with the bound answers `restricted`.
class CaughtBoundProver : public pork::IProver {
 public:
  pork::ProofResult restricted = std::vector<ProofFailure>{};
  std::string configuration() const override { return "caught bound"; }
  pork::ProofResult prove(const std::string& p) override {
    if (!p.starts_with("#define PORK_TRY_PRE (")) return std::unexpected(pork::ProverError{"cbmc timed out", true});
    if (p.ends_with("<witness>")) return std::vector<ProofFailure>{{pork::kSatisfiableMarker, "x.cpp", 1, ""}};
    return restricted;
  }
};

Verdict runCaughtBound(const pork::ProofResult& restricted) {
  FunctionFacts f = catching(fn("f"));
  (**f.c).boundWitness = "<witness>";
  (**f.c).boundCandidates = {"x <= 16"};
  FactsMap facts{{f.usr, f}};
  std::map<std::string, Verdict> verdicts{{f.usr, Verdict::stone()}};
  CaughtBoundProver prover;
  prover.restricted = restricted;
  pork::silver(facts, verdicts, prover);
  return verdicts.at(f.usr);
}

}  // namespace

TEST(Silver, ModelBWithOnlyACaughtThrowLeavesTheVerdictOfModelA) {
  // As a finding of the model: model B proved nothing more, the second
  // proof runs, and nothing names the caught throw as an error.
  auto r = runModelBCaught(std::vector<ProofFailure>{kCaught}, std::vector<ProofFailure>{});
  const Verdict& v = r.verdicts.at("usr:a");
  EXPECT_EQ(r.modelBRuns, 1u);
  EXPECT_EQ(v.kind, Verdict::Kind::silver);
  EXPECT_EQ(v.sizeBound, 16u);
  EXPECT_TRUE(v.findings.empty());
  EXPECT_FALSE(v.reason.contains("throw")) << v.reason;
}

TEST(Silver, ModelBKeepsTheOtherErrorBesideACaughtThrow) {
  auto r = runModelBCaught(std::vector<ProofFailure>{kCaught, kPost}, std::vector<ProofFailure>{});
  const Verdict& v = r.verdicts.at("usr:a");
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_TRUE(v.reason.starts_with("postcondition r > 0 at x.cpp:9 (with a std::vector of any size)")) << v.reason;
  ASSERT_EQ(v.findings.size(), 1u);
  EXPECT_EQ(v.modelInputs, "x = -1");
}

TEST(Silver, WideProofWithOnlyACaughtThrowIsANote) {
  auto r = runModelBCaught(std::vector<ProofFailure>{{std::string(pork::kLoopBoundFailure) + "64 rounds", "x.cpp", 3, ""}},
                           std::vector<ProofFailure>{kCaught});
  const Verdict& v = r.verdicts.at("usr:a");
  EXPECT_EQ(v.kind, Verdict::Kind::silver);
  EXPECT_TRUE(v.findings.empty());
  EXPECT_EQ(v.proverNote,
            "a throw in 'thrower' that a handler catches, not handled yet with inputs of up to 32 elements, above "
            "--vector-bound");
}

TEST(Silver, WideProofKeepsTheOtherErrorBesideACaughtThrow) {
  auto r = runModelBCaught(std::vector<ProofFailure>{{std::string(pork::kLoopBoundFailure) + "64 rounds", "x.cpp", 3, ""}},
                           std::vector<ProofFailure>{kCaught, kPost});
  const Verdict& v = r.verdicts.at("usr:a");
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_EQ(v.reason, "postcondition r > 0 at x.cpp:9 (with inputs of up to 32 elements, above --vector-bound)");
  ASSERT_EQ(v.findings.size(), 1u);
  EXPECT_EQ(v.modelInputs, "x = -1");
}

TEST(Silver, BoundSearchWithOnlyACaughtThrowProvesNoBound) {
  // Neither a proved bound nor a finding: the search is inconclusive.
  const Verdict v = runCaughtBound(std::vector<ProofFailure>{kCaught});
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_TRUE(v.findings.empty());
  EXPECT_FALSE(v.reason.contains("PORK_PROVED_FOR")) << v.reason;
  EXPECT_FALSE(v.reason.contains("throw std::out_of_range")) << v.reason;
  EXPECT_TRUE(v.reason.contains("bound search inconclusive, tried x <= 16")) << v.reason;
  EXPECT_TRUE(v.limitHit);
}

TEST(Silver, BoundSearchKeepsTheOtherErrorBesideACaughtThrow) {
  const Verdict v = runCaughtBound(std::vector<ProofFailure>{kCaught, kPost});
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_TRUE(v.reason.starts_with("postcondition r > 0 at x.cpp:9")) << v.reason;
  ASSERT_EQ(v.findings.size(), 1u);
  ASSERT_EQ(v.findingParts.size(), 1u);
  EXPECT_EQ(v.findingParts.front().line, 9u);
  EXPECT_EQ(v.modelInputs, "x = -1");
  EXPECT_FALSE(v.limitHit);
}

// SLV-43 with SLV-110: a comparator's order proof that only finds a throw
// its handler catches is no counterexample to the order. It keeps the
// caller's own finding; it still keeps a clean caller from Silver; a real
// counterexample to the order still decides.
namespace {

class OrderProver : public pork::IProver {
 public:
  pork::ProofResult order = std::vector<ProofFailure>{};
  std::vector<ProofFailure> use{};  // the failures of use's own proof
  std::string configuration() const override { return "order"; }
  pork::ProofResult prove(const std::string& p) override {
    if (p.ends_with("<order>")) return order;
    if (p.ends_with("<entry use>")) return use;
    return std::vector<ProofFailure>{};
  }
};

Verdict runOrder(const pork::ProofResult& order, std::vector<ProofFailure> use) {
  FunctionFacts less = fn("less");
  (**less.c).order = "<order>";
  less.caughtThrows.emplace(std::pair{std::string("subject.cpp"), 7u}, "leaf");
  FunctionFacts user = fn("use");
  user.callees.emplace(std::string(pork::kOrderPrefix) + less.usr, pork::Callee{"less", "less", false});
  FactsMap facts{{less.usr, less}, {user.usr, user}};
  std::map<std::string, Verdict> verdicts{{less.usr, Verdict::stone()}, {user.usr, Verdict::stone()}};
  OrderProver prover;
  prover.order = order;
  prover.use = std::move(use);
  pork::silver(facts, verdicts, prover);
  return verdicts.at(user.usr);
}

const ProofFailure kUsePost{"postcondition result > 0", "subject.cpp", 15, "", "x = -2"};
const ProofFailure kOrderCaught{"throw std::invalid_argument is reachable", "subject.cpp", 7, ""};

}  // namespace

TEST(Silver, CaughtOnlyOrderProofKeepsTheCallersOwnFinding) {
  for (const pork::ProofResult& order : {pork::ProofResult{std::vector<ProofFailure>{}},
                                         pork::ProofResult{std::vector<ProofFailure>{kOrderCaught}}}) {
    const Verdict v = runOrder(order, {kUsePost});
    EXPECT_EQ(v.kind, Verdict::Kind::stone);
    EXPECT_TRUE(v.reason.starts_with("postcondition result > 0 at subject.cpp:15")) << v.reason;
    ASSERT_EQ(v.findings.size(), 1u);
    ASSERT_EQ(v.findingParts.size(), 1u);
    EXPECT_EQ(v.findingParts.front().line, 15u);
    EXPECT_EQ(v.modelInputs, "x = -2");
  }
}

TEST(Silver, CaughtOnlyOrderProofKeepsACleanCallerFromSilver) {
  const Verdict v = runOrder(std::vector<ProofFailure>{kOrderCaught}, {});
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_EQ(v.reason.rfind("the comparator less is not shown to be a strict weak order: Silver does not handle a "
                           "throw in 'leaf'", 0), 0u) << v.reason;
  EXPECT_TRUE(v.findings.empty());
  EXPECT_TRUE(v.modelInputs.empty());
}

TEST(Silver, ARealOrderCounterexampleStillDecides) {
  const ProofFailure broken{"strict weak order: irreflexivity", "subject.cpp", 3, "", "a = 1"};
  const Verdict v = runOrder(std::vector<ProofFailure>{broken, kOrderCaught}, {kUsePost});
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_TRUE(v.reason.starts_with("the comparator less is not shown to be a strict weak order: strict weak order: "
                                   "irreflexivity at subject.cpp:3")) << v.reason;
  EXPECT_FALSE(v.reason.contains("Silver does not handle")) << v.reason;
  EXPECT_TRUE(v.findings.empty());
}

// The same for an overridden method's interface contract (Liskov).
namespace {

class LspProver : public pork::IProver {
 public:
  pork::ProofResult lsp = std::vector<ProofFailure>{};
  std::vector<ProofFailure> own{};  // the failures of impl's own proof
  std::string configuration() const override { return "lsp"; }
  pork::ProofResult prove(const std::string& p) override {
    if (p.ends_with("<lsp entry>")) return lsp;
    if (p.ends_with("<entry impl>")) return own;
    return std::vector<ProofFailure>{};
  }
};

Verdict runLsp(const pork::ProofResult& lsp, std::vector<ProofFailure> own) {
  FunctionFacts contract = fn("contract");
  contract.contractFor = "usr:method";
  FunctionFacts impl = fn("impl");
  (**impl.c).lsp = {{"usr:method", "<lsp entry>"}};
  impl.caughtThrows.emplace(std::pair{std::string("subject.cpp"), 7u}, "leaf");
  FactsMap facts{{contract.usr, contract}, {impl.usr, impl}};
  std::map<std::string, Verdict> verdicts{{contract.usr, Verdict::stone()}, {impl.usr, Verdict::stone()}};
  LspProver prover;
  prover.lsp = lsp;
  prover.own = std::move(own);
  pork::silver(facts, verdicts, prover);
  return verdicts.at(impl.usr);
}

}  // namespace

TEST(Silver, CaughtOnlyContractProofKeepsTheMethodsOwnFinding) {
  const Verdict clean = runLsp(std::vector<ProofFailure>{}, {});
  ASSERT_EQ(clean.kind, Verdict::Kind::silver) << clean.reason;  // the set-up proves the contract
  const Verdict v = runLsp(std::vector<ProofFailure>{kOrderCaught}, {kUsePost});
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_TRUE(v.reason.starts_with("postcondition result > 0 at subject.cpp:15")) << v.reason;
  ASSERT_EQ(v.findings.size(), 1u);
  EXPECT_EQ(v.modelInputs, "x = -2");
}

TEST(Silver, CaughtOnlyContractProofKeepsACleanMethodFromSilver) {
  const Verdict v = runLsp(std::vector<ProofFailure>{kOrderCaught}, {});
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_EQ(v.reason.rfind("does not satisfy the contract of 'contract': Silver does not handle a throw in 'leaf'", 0),
            0u) << v.reason;
  EXPECT_TRUE(v.findings.empty());
}

TEST(Silver, AContractCounterexampleStillDecides) {
  const ProofFailure broken{"postcondition of the contract", "subject.cpp", 3, "", "a = 1"};
  const Verdict v = runLsp(std::vector<ProofFailure>{broken, kOrderCaught}, {});
  EXPECT_EQ(v.kind, Verdict::Kind::stone);
  EXPECT_TRUE(v.reason.starts_with("does not satisfy the contract of 'contract': postcondition of the contract at "
                                   "subject.cpp:3")) << v.reason;
}
