#include "Classify.hpp"

#include <gtest/gtest.h>

using pork::Callee;
using pork::FactsMap;
using pork::FunctionFacts;
using pork::Reason;
using pork::TrustList;
using pork::Verdict;

namespace {

// fn("a", {"b", "c"}) = lokalt godkänd a som anropar b och c.
FunctionFacts fn(const std::string& name, std::initializer_list<std::string> callees = {},
                 Reason local = std::nullopt) {
  FunctionFacts f;
  f.usr = "usr:" + name;
  f.name = name;
  f.local = std::move(local);
  for (const auto& c : callees) f.callees.emplace("usr:" + c, Callee{c, c, false});
  return f;
}

FunctionFacts trustedFn(const std::string& name) {
  FunctionFacts f = fn(name, {}, "would fail if analysed");
  f.trusted = true;
  return f;
}

// a anropar en deklaration (utan definition) som är märkt pork::trusted.
FunctionFacts callsAnnotatedDecl(const std::string& name, const std::string& decl) {
  FunctionFacts f = fn(name);
  f.callees.emplace("usr:" + decl, Callee{decl, decl, true});
  return f;
}

std::map<std::string, Verdict> run(std::initializer_list<FunctionFacts> fs, TrustList trust = {}) {
  FactsMap facts;
  for (const auto& f : fs) facts.emplace(f.usr, f);
  return classify(facts, trust);
}

Verdict stoneAssuming(pork::Assumptions assumptions) {
  Verdict v = Verdict::stone();
  v.assumptions = std::move(assumptions);
  return v;
}

}  // namespace

TEST(Classify, LocallyOkLeafIsStone) {
  EXPECT_EQ(run({fn("a")}).at("usr:a"), Verdict::stone());
}

TEST(Classify, LocalReasonIsKept) {
  EXPECT_EQ(run({fn("a", {}, "uses global")}).at("usr:a"), Verdict::notStone("uses global"));
}

TEST(Classify, CallingUndefinedFunctionIsNotStone) {
  EXPECT_EQ(run({fn("a", {"missing"})}).at("usr:a"),
            Verdict::notStone("calls 'missing' with no definition in the analysed sources "
                              "(trust it with 'missing' in a trust file)"));
}

// STN-24: the global allocation and deallocation functions are not in the
// built-in trust list; the reason names the owner types first.
TEST(Classify, UntrustedAllocationFunctionNamesOwnerTypes) {
  for (const std::string op : {"operator new", "operator new[]", "operator delete", "operator delete[]"})
    EXPECT_EQ(run({fn("a", {op})}).at("usr:a"),
              Verdict::notStone("calls '" + op +
                                "' with no definition in the analysed sources, which is not trusted: use "
                                "std::make_unique, std::vector or another owner type, or name 'operator new' and "
                                "'operator delete' (or their [] forms) in a trust file (STN-24)"))
        << op;
}

// A delete first in callee order gives way to the new that made the object.
TEST(Classify, UntrustedNewBeforeDelete) {
  for (const auto& [del, op] : {std::pair<std::string, std::string>{"operator delete", "operator new"},
                                {"operator delete[]", "operator new[]"}}) {
    Verdict v = run({fn("a", {del, op})}).at("usr:a");
    EXPECT_NE(v.reason.find("calls '" + op + "'"), std::string::npos) << v.reason;
  }
}

TEST(Classify, NonStoneSpreadsTransitivelyToCallers) {
  auto v = run({fn("a", {"b"}), fn("b", {"c"}), fn("c", {}, "uses global")});
  EXPECT_EQ(v.at("usr:b"), Verdict::notStone("calls non-stone 'c'"));
  EXPECT_EQ(v.at("usr:a"), Verdict::notStone("calls non-stone 'b'"));
}

TEST(Classify, StoneCalleeKeepsCallerStone) {
  EXPECT_EQ(run({fn("a", {"b"}), fn("b")}).at("usr:a"), Verdict::stone());
}

TEST(Classify, MutualRecursionBetweenOkFunctionsIsStone) {
  auto v = run({fn("even", {"odd"}), fn("odd", {"even"})});
  EXPECT_EQ(v.at("usr:even"), Verdict::stone());
  EXPECT_EQ(v.at("usr:odd"), Verdict::stone());
}

TEST(Classify, CycleWithOneBadMemberIsNotStone) {
  auto v = run({fn("a", {"b"}), fn("b", {"c"}), fn("c", {"a"}, "uses global")});
  EXPECT_EQ(v.at("usr:a").kind, Verdict::Kind::notStone);
  EXPECT_EQ(v.at("usr:b").kind, Verdict::Kind::notStone);
  EXPECT_EQ(v.at("usr:c"), Verdict::notStone("uses global"));
}

// --- Betrodda funktioner ---

TEST(Classify, UndefinedCalleeInTrustListBecomesAssumption) {
  auto v = run({fn("a", {"hypot"})}, TrustList{{"hypot"}, {}});
  EXPECT_EQ(v.at("usr:a"), stoneAssuming({"hypot"}));
}

TEST(Classify, UndefinedCalleeAnnotatedTrustedBecomesAssumption) {
  auto v = run({callsAnnotatedDecl("a", "ext")});
  EXPECT_EQ(v.at("usr:a"), stoneAssuming({"ext"}));
}

TEST(Classify, TrustedFunctionIgnoresItsOwnBodyAndCallees) {
  FunctionFacts t = trustedFn("t");
  t.callees.emplace("usr:missing", Callee{"missing", "missing", false});
  auto v = run({t, fn("a", {"t"})});
  EXPECT_EQ(v.at("usr:t"), Verdict::trust());
  EXPECT_EQ(v.at("usr:a"), stoneAssuming({"t"}));
}

TEST(Classify, TrustListDoesNotOverrideAnalysis) {
  auto v = run({fn("a", {"b"}), fn("b", {}, "uses global")}, TrustList{{"b"}, {}});
  EXPECT_EQ(v.at("usr:b"), Verdict::notStone("uses global"));
  EXPECT_EQ(v.at("usr:a"), Verdict::notStone("calls non-stone 'b'"));
}

TEST(Classify, AssumptionsPropagateTransitivelyAndMerge) {
  auto v = run({fn("top", {"left", "right"}), fn("left", {"hypot"}), fn("right", {"fabs"})},
               TrustList{{"hypot", "fabs"}, {}});
  EXPECT_EQ(v.at("usr:top"), stoneAssuming({"fabs", "hypot"}));
}

TEST(Classify, AssumptionsReachAllMembersOfACycle) {
  auto v = run({fn("even", {"odd"}), fn("odd", {"even", "hypot"})}, TrustList{{"hypot"}, {}});
  EXPECT_EQ(v.at("usr:even"), stoneAssuming({"hypot"}));
  EXPECT_EQ(v.at("usr:odd"), stoneAssuming({"hypot"}));
}

TEST(Classify, TrustListMatchesAndReportsQualifiedName) {
  FunctionFacts a = fn("a");
  a.callees.emplace("usr:clamp<float>", Callee{"std::clamp<float>", "std::clamp", false});
  a.callees.emplace("usr:clamp<int>", Callee{"std::clamp<int>", "std::clamp", false});
  auto v = run({a}, TrustList{{"std::clamp"}, {}});
  EXPECT_EQ(v.at("usr:a"), stoneAssuming({"std::clamp"}));  // en post, inte en per instans
}

TEST(Classify, TrustListWildcardCoversAllMembers) {
  FunctionFacts a = fn("a");
  a.callees.emplace("usr:reset", Callee{"std::optional<int>::reset", "std::optional::reset", false});
  a.callees.emplace("usr:ctor", Callee{"std::optional<int>::optional", "std::optional::optional", false});
  auto v = run({a}, TrustList{{"std::optional::*"}, {}});
  EXPECT_EQ(v.at("usr:a"), stoneAssuming({"std::optional::optional", "std::optional::reset"}));
}

TEST(Classify, WildcardDoesNotMatchOtherScopes) {
  FunctionFacts a = fn("a");
  a.callees.emplace("usr:x", Callee{"std::optionalish::f", "std::optionalish::f", false});
  auto v = run({a}, TrustList{{"std::optional::*"}, {}});
  EXPECT_EQ(v.at("usr:a").kind, Verdict::Kind::notStone);
}

TEST(Classify, AssumedTypesBecomeAssumptionsAndPropagate) {
  FunctionFacts leaf = fn("leaf");
  leaf.assumedTypes = {"type std::optional"};
  auto v = run({fn("top", {"leaf"}), leaf});
  EXPECT_EQ(v.at("usr:leaf"), stoneAssuming({"type std::optional"}));
  EXPECT_EQ(v.at("usr:top"), stoneAssuming({"type std::optional"}));
}

TEST(Classify, AssumedTypesDoNotRescueNonStone) {
  FunctionFacts f = fn("f", {}, "uses global");
  f.assumedTypes = {"type std::optional"};
  EXPECT_EQ(run({f}).at("usr:f"), Verdict::notStone("uses global"));
}

// STN-17: en lokal utan initierare som T&-argument. Den anropades
// faktum om parametern avgör; utan faktum underkänns anroparen.
namespace {
FunctionFacts passesUnassigned(const std::string& name, const std::string& callee, unsigned index) {
  FunctionFacts f = fn(name, {callee});
  f.outCalls.push_back({"usr:" + callee, index, "local variable 'x' without initializer is passed to '" + callee + "', which"});
  return f;
}
FunctionFacts writesParam(const std::string& name, unsigned index, std::string why) {
  FunctionFacts f = fn(name);
  f.paramInit[index] = std::move(why);
  return f;
}
}  // namespace

TEST(Classify, OutArgumentToCalleeThatWritesItIsStone) {
  EXPECT_EQ(run({passesUnassigned("a", "set", 0), writesParam("set", 0, "")}).at("usr:a"), Verdict::stone());
}

TEST(Classify, OutArgumentToCalleeThatReadsFirstIsNotStone) {
  EXPECT_EQ(run({passesUnassigned("a", "set", 0), writesParam("set", 0, "reads 'out' before writing it")}).at("usr:a"),
            Verdict::notStone("local variable 'x' without initializer is passed to 'set', which reads 'out' before "
                              "writing it"));
}

TEST(Classify, OutArgumentChecksTheRightParameter) {
  FunctionFacts set = writesParam("set", 0, "");
  set.paramInit[1] = "may return without writing all of 'b'";
  EXPECT_EQ(run({passesUnassigned("a", "set", 1), set}).at("usr:a"),
            Verdict::notStone("local variable 'x' without initializer is passed to 'set', which may return without "
                              "writing all of 'b'"));
}

// STN-17, per part: a caller that needs only some parts of the local is
// enough with a callee that writes those on every return.
namespace {
FunctionFacts writesParts(const std::string& name, unsigned index, std::set<std::string> parts) {
  FunctionFacts f = writesParam(name, index, "may return without writing all of 'out'");
  f.paramWrites[index] = std::move(parts);
  return f;
}
FunctionFacts needsParts(const std::string& name, const std::string& callee, std::set<std::string> parts) {
  FunctionFacts f = passesUnassigned(name, callee, 0);
  f.outCalls.back().parts = std::move(parts);
  return f;
}
}  // namespace

TEST(Classify, OutArgumentNeedingWrittenPartsIsStone) {
  EXPECT_EQ(run({needsParts("a", "set", {"a"}), writesParts("set", 0, {"a", "n"})}).at("usr:a"), Verdict::stone());
}

TEST(Classify, OutArgumentNeedingAnUnwrittenPartIsNotStone) {
  EXPECT_EQ(run({needsParts("a", "set", {"a", "b"}), writesParts("set", 0, {"a"})}).at("usr:a"),
            Verdict::notStone("local variable 'x' without initializer is passed to 'set', which may return without "
                              "writing all of 'out'"));
}

TEST(Classify, OutArgumentWithoutPartsNeedsAllOfIt) {
  EXPECT_EQ(run({passesUnassigned("a", "set", 0), writesParts("set", 0, {"a"})}).at("usr:a"),
            Verdict::notStone("local variable 'x' without initializer is passed to 'set', which may return without "
                              "writing all of 'out'"));
}

TEST(Classify, OutArgumentWithoutFactIsNotStone) {
  EXPECT_EQ(run({passesUnassigned("a", "set", 0), fn("set")}).at("usr:a"),
            Verdict::notStone("local variable 'x' without initializer is passed to 'set', which does not write it"));
}

// Över enheter (STN-89): lånemodellen antog att den anropade behåller
// ett std::unique_ptr<T>&-argument; den anropades keptOwners avgör.
namespace {
FunctionFacts passesOwner(const std::string& name, const std::string& callee, unsigned index) {
  FunctionFacts f = fn(name, {callee});
  f.keptCalls.push_back({"usr:" + callee, index, "'p' is passed to '" + callee + "', defined in another unit, which"});
  return f;
}
FunctionFacts keeps(const std::string& name, std::set<unsigned> params) {
  FunctionFacts f = fn(name);
  f.keptOwners = std::move(params);
  return f;
}
}  // namespace

TEST(Classify, OwnerToCalleeThatKeepsItIsStone) {
  EXPECT_EQ(run({passesOwner("a", "touch", 0), keeps("touch", {0})}).at("usr:a"), Verdict::stone());
}

TEST(Classify, OwnerToCalleeThatMayEmptyItIsNotStone) {
  EXPECT_EQ(run({passesOwner("a", "drop", 1), keeps("drop", {0})}).at("usr:a"),
            Verdict::notStone("loans: 'p' is passed to 'drop', defined in another unit, which may leave it empty"));
}

TEST(Classify, OwnerToCalleeNotAnalysedIsNotStone) {
  EXPECT_EQ(run({passesOwner("a", "gone", 0)}).at("usr:a").kind, Verdict::Kind::notStone);
}

// the loan model assumed that a callee in another unit requires nothing
// of a reference argument that may be empty in part; the callee's
// unrequiredParams decide.
namespace {
FunctionFacts passesEmpty(const std::string& name, const std::string& callee, unsigned index) {
  FunctionFacts f = fn(name, {callee});
  f.unrequiredCalls.push_back(
      {"usr:" + callee, index, "'s', which may be empty, is passed to '" + callee + "', defined in another unit, which"});
  return f;
}
FunctionFacts requiresNothingOf(const std::string& name, std::set<unsigned> params) {
  FunctionFacts f = fn(name);
  f.unrequiredParams = std::move(params);
  return f;
}
}  // namespace

TEST(Classify, EmptyToCalleeThatRequiresNothingIsStone) {
  EXPECT_EQ(run({passesEmpty("a", "fill", 0), requiresNothingOf("fill", {0})}).at("usr:a"), Verdict::stone());
}

TEST(Classify, EmptyToCalleeThatRequiresItIsNotStone) {
  EXPECT_EQ(run({passesEmpty("a", "read", 1), requiresNothingOf("read", {0})}).at("usr:a"),
            Verdict::notStone("loans: 's', which may be empty, is passed to 'read', defined in another unit, which may "
                              "require it non-empty"));
}

// the same for a pointer that may be null.
TEST(Classify, NullToCalleeThatDereferencesItIsNotStone) {
  FunctionFacts a = fn("a", {"read"});
  a.unrequiredCalls.push_back({"usr:read", 0, "'g', which may be null, is passed to 'read', defined in another unit, which"});
  EXPECT_EQ(run({a, requiresNothingOf("read", {})}).at("usr:a"),
            Verdict::notStone("loans: 'g', which may be null, is passed to 'read', defined in another unit, which may "
                              "require it non-null"));
  EXPECT_EQ(run({a, requiresNothingOf("read", {0})}).at("usr:a"), Verdict::stone());
}

TEST(Classify, EmptyToCalleeNotAnalysedIsNotStone) {
  EXPECT_EQ(run({passesEmpty("a", "gone", 0)}).at("usr:a").kind, Verdict::Kind::notStone);
}

// wide output on a standard FILE next to byte output on the same FILE
// anywhere in the analysed program is undefined; the wide side is rejected.
namespace {
FunctionFacts writes(const std::string& name, const std::string& stream) {
  FunctionFacts f = fn(name);
  f.callees.emplace("output:" + stream, Callee{stream, "output " + stream, true});
  return f;
}
}  // namespace

TEST(Classify, WideOutputAloneIsStone) {
  auto v = run({writes("w", "std::wcout"), writes("f", "std::ofstream")});
  EXPECT_EQ(v.at("usr:w").kind, Verdict::Kind::stone);
}

TEST(Classify, WideOutputNextToByteOutputIsNotStone) {
  auto v = run({writes("w", "std::wcout"), writes("n", "printf"), fn("caller", {"w"})});
  EXPECT_EQ(v.at("usr:w").kind, Verdict::Kind::notStone);
  EXPECT_NE(v.at("usr:w").reason.find("writes bytes to stdout (printf)"), std::string::npos);
  EXPECT_EQ(v.at("usr:n").kind, Verdict::Kind::stone);
  EXPECT_EQ(v.at("usr:caller").kind, Verdict::Kind::notStone);
}

TEST(Classify, WideOutputOnTheOtherFileIsStone) {
  auto v = run({writes("e", "std::wcerr"), writes("o", "std::cout"), writes("w", "std::wcout"), writes("l", "std::clog")});
  EXPECT_EQ(v.at("usr:e").kind, Verdict::Kind::notStone);  // std::clog is stderr
  EXPECT_EQ(v.at("usr:w").kind, Verdict::Kind::notStone);  // std::cout is stdout
  auto apart = run({writes("e", "std::wcerr"), writes("o", "std::cout"), writes("p", "std::println")});
  EXPECT_EQ(apart.at("usr:e").kind, Verdict::Kind::stone);
}

TEST(Classify, WideOutputNextToUnknownFileIsNotStone) {
  auto v = run({writes("e", "std::wclog"), writes("f", "fprintf")});
  EXPECT_EQ(v.at("usr:e").kind, Verdict::Kind::notStone);
  EXPECT_NE(v.at("usr:e").reason.find("writes bytes to stderr (fprintf)"), std::string::npos);
}

// STN-190: a task of std::async is followed transitively: the program's own
// functions, then what has no definition (std, output, a trust file).
namespace {
FunctionFacts startsTask(const std::string& name, const std::string& task) {
  FunctionFacts f = fn(name);
  f.callees.emplace(std::string(pork::kAsyncPrefix) + "usr:" + task, Callee{"'" + task + "'", "std::async task", true});
  f.callees.emplace("usr:std::async", Callee{"std::async", "std::async", true});
  return f;
}
}  // namespace

TEST(Classify, AsyncTaskOfStdOnlyIsStone) {
  FunctionFacts task = fn("work");
  task.callees.emplace("usr:std::vector::size", Callee{"std::vector::size", "std::vector::size", true});
  auto v = run({startsTask("a", "work"), task});
  EXPECT_EQ(v.at("usr:a").kind, Verdict::Kind::stone);
  EXPECT_TRUE(v.at("usr:a").assumptions.contains("std::async"));
  EXPECT_FALSE(v.at("usr:a").assumptions.contains("std::async task"));
}

TEST(Classify, AsyncTaskReachingOutputIsNotStone) {
  FunctionFacts leaf = fn("say");
  leaf.callees.emplace("usr:out", Callee{"std::cout", "output std::cout", true});
  auto v = run({startsTask("a", "work"), fn("work", {"say"}), leaf});
  EXPECT_EQ(v.at("usr:work").kind, Verdict::Kind::stone);  // only the task is the problem
  EXPECT_EQ(v.at("usr:a"), Verdict::notStone("calls std::async with 'work', which runs in another thread and does "
                                              "input or output ('std::cout') (STN-190)"));
}

TEST(Classify, AsyncTaskReachingTrustFileOrSharedStdIsNotStone) {
  TrustList trust;
  trust.names.insert("ext");
  auto v = run({startsTask("a", "work"), fn("work", {"ext"})}, trust);
  EXPECT_EQ(v.at("usr:work").kind, Verdict::Kind::stone);
  EXPECT_EQ(v.at("usr:a").kind, Verdict::Kind::notStone);
  EXPECT_NE(v.at("usr:a").reason.find("calls 'ext', which has no definition"), std::string::npos);
  FunctionFacts dice = fn("dice");
  dice.callees.emplace("usr:rand", Callee{"rand", "std::rand", true});
  auto w = run({startsTask("b", "dice"), dice});
  EXPECT_EQ(w.at("usr:b"), Verdict::notStone("calls std::async with 'dice', which runs in another thread and calls "
                                              "'rand', which uses state shared by every thread (STN-190)"));
}

TEST(Classify, AsyncTaskThatIsNotStoneIsNamed) {
  auto v = run({startsTask("a", "work"), fn("work", {}, "uses global")});
  EXPECT_EQ(v.at("usr:a").kind, Verdict::Kind::notStone);
}

TEST(Classify, AsyncWhileTheProgramChangesTheLocaleIsNotStone) {
  FunctionFacts init = fn("init");
  init.callees.emplace("usr:setlocale", Callee{"setlocale", "std::setlocale", true});
  TrustList trust;
  trust.names.insert("std::setlocale");
  auto v = run({startsTask("a", "work"), fn("work"), init}, trust);
  EXPECT_EQ(v.at("usr:init").kind, Verdict::Kind::stone);
  EXPECT_EQ(v.at("usr:a").kind, Verdict::Kind::notStone);
  EXPECT_NE(v.at("usr:a").reason.find("changes the locale with std::setlocale"), std::string::npos);
  EXPECT_EQ(run({startsTask("b", "work"), fn("work")}).at("usr:b").kind, Verdict::Kind::stone);
}

TEST(Classify, LockOnlyCoversCallsInsideGuard) {
  auto caller = fn("caller", {"callee"});
  caller.locks = "Counter";
  auto callee = fn("callee");
  callee.locks = "Counter";
  EXPECT_EQ(run({caller, callee}).at("usr:caller"), Verdict::stone());
  caller.heldCalls.insert(callee.usr);
  EXPECT_EQ(run({caller, callee}).at("usr:caller").kind, Verdict::Kind::notStone);
  callee.requiresLock = true;
  EXPECT_EQ(run({caller, callee}).at("usr:caller"), Verdict::stone());
}

TEST(Classify, LockFollowsHelperEffectsAcrossCalls) {
  auto caller = fn("caller", {"helper"});
  caller.locks = "Counter";
  auto helper = fn("helper", {"leaf"});
  auto leaf = fn("leaf");
  for (auto hazard : {pork::LockHazard::thread, pork::LockHazard::indirect}) {
    leaf.failureWhenHeld = hazard;
    caller.heldCalls.clear();
    EXPECT_EQ(run({caller, helper, leaf}).at("usr:caller"), Verdict::stone());
    caller.heldCalls.insert(helper.usr);
    auto verdicts = run({caller, helper, leaf});
    EXPECT_EQ(verdicts.at("usr:caller").kind, Verdict::Kind::notStone);
    EXPECT_EQ(verdicts.at("usr:helper"), Verdict::stone());
  }
}
