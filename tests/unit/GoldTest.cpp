#include "Gold.hpp"
#include "Silver.hpp"

#include <gtest/gtest.h>

namespace {

using namespace pork;
using Status = GoldResult::Status;

class ProbeProver : public IProver {
 public:
  std::vector<std::string> seen;
  std::string configuration() const override { return "test"; }
  ProofResult prove(const std::string& program) override {
    seen.push_back(program);
    if (program == "pair") return std::vector<ProofFailure>{{kUniqueMarker, "", 0, "", "two results"}};
    if (program == "unrelated") return std::vector<ProofFailure>{{"overflow", "", 0, ""}};
    if (program.ends_with("limit")) return std::unexpected(ProverError{"timeout", true});
    if (program.contains(kGoldMarker)) return std::vector<ProofFailure>{{kGoldMarker, "", 0, ""}};
    return std::vector<ProofFailure>{};
  }
};

TEST(Gold, RestrictedTimeoutNamesTheAttemptedRange) {
  ProbeProver prover;
  std::map<std::string, Verdict> verdicts;
  auto& v = verdicts["f"];
  v.kind = Verdict::Kind::silver;
  gold({{"f", "limit", true, "limit", "x <= 8", 7, 2}}, verdicts, prover, 1);
  EXPECT_EQ(prover.seen.size(), 4u);
  EXPECT_EQ(v.gold.status, Status::unknown);
  EXPECT_TRUE(v.gold.detail.contains("within PORK_PROVED_FOR(x <= 8)"));
  ASSERT_EQ(v.notes.size(), 1u);
  EXPECT_TRUE(v.notes.front().text.contains("within PORK_PROVED_FOR(x <= 8)"));
  EXPECT_EQ(v.notes.front().line, 7u);
  EXPECT_TRUE(v.provedFor.empty());
}

TEST(Gold, RequiresOnlyTheDedicatedFailure) {
  std::vector<ProofFailure> failures;
  EXPECT_EQ(checkGold(failures).status, Status::nonrestricting);
  failures.push_back({kGoldMarker, "test.cpp", 1, ""});
  EXPECT_EQ(checkGold(failures).status, Status::proved);
  failures.front().missingFunction = "unavailable";
  EXPECT_EQ(checkGold(failures).status, Status::unknown);
  failures.front().missingFunction.clear();
  failures.push_back({"division by zero", "test.cpp", 2, ""});
  EXPECT_EQ(checkGold(failures).status, Status::unknown);
  failures.resize(1);
  failures.front().description += " extra";
  EXPECT_EQ(checkGold(failures).status, Status::unknown);
  EXPECT_EQ(checkGold(std::unexpected(ProverError{"timeout", true})).status, Status::unknown);
}

TEST(Gold, ProbeSharesDeclarationsButDoesNotRunTheImplementation) {
  FunctionFacts f;
  f.name = f.usr = "root";
  f.c = CFunction{};
  CFunction& c = **f.c;
  c.name = f.name;
  c.decls = {{"type", "<type>"}};
  c.prototype = "<prototype>";
  c.definition = "<body>";
  c.entry = "<entry>";
  c.goldEntry = kGoldMarker;
  ProbeProver prover;
  std::map<std::string, Verdict> verdicts{{f.usr, Verdict::stone()}};
  auto probes = silver({{f.usr, f}}, verdicts, prover);
  ASSERT_EQ(prover.seen.size(), 1u);
  EXPECT_EQ(prover.seen.front(), "<type><prototype><body><entry>");
  gold(std::move(probes), verdicts, prover);
  ASSERT_EQ(prover.seen.size(), 2u);
  EXPECT_EQ(prover.seen.back(), std::string("<type><prototype>") + kGoldMarker);
  EXPECT_EQ(verdicts.at(f.usr).gold.status, Status::proved);
}

TEST(Gold, SkipsDemotedAndUnselectedFunctionsAndPreservesBounds) {
  ProbeProver prover;
  auto v = Verdict::stone();
  v.kind = Verdict::Kind::silver;
  v.sizeBound = 8;
  std::map<std::string, Verdict> verdicts{{"failed", Verdict::stone()}, {"bounded", v}, {"skipped", v}, {"stub", v}};
  gold({{"failed", kGoldMarker, true}, {"bounded", kGoldMarker, true},
        {"skipped", kGoldMarker, false}, {"stub", std::nullopt, true}}, verdicts, prover);
  EXPECT_EQ(prover.seen.size(), 1u);
  EXPECT_EQ(verdicts.at("failed"), Verdict::stone());
  EXPECT_EQ(verdicts.at("skipped").gold.status, Status::notRun);
  EXPECT_EQ(verdicts.at("stub").gold.status, Status::unknown);
  EXPECT_EQ(verdicts.at("bounded").gold.status, Status::proved);
  EXPECT_EQ(verdicts.at("bounded").sizeBound, 8u);
  EXPECT_EQ(verdicts.at("bounded").kind, Verdict::Kind::silver);
}

TEST(Gold, ReturnUniquenessNeedsACompletedQueryAndPreservesGold) {
  ProbeProver prover;
  auto v = Verdict::stone();
  v.kind = Verdict::Kind::silver;
  std::map<std::string, Verdict> verdicts;
  std::vector<ContractProbe> probes;
  for (const char* q : {"equal", "pair", "unrelated", "limit"}) {
    verdicts[q] = v;
    probes.push_back({q, kGoldMarker, true, q});
  }
  gold(std::move(probes), verdicts, prover);
  using U = Verdict::Uniqueness;
  EXPECT_EQ(verdicts.at("equal").uniqueness, U::unique);
  EXPECT_EQ(verdicts.at("pair").uniqueness, U::multiple);
  EXPECT_EQ(verdicts.at("pair").uniquenessWitness, "two results");
  EXPECT_EQ(verdicts.at("unrelated").uniqueness, U::unknown);
  EXPECT_EQ(verdicts.at("limit").uniqueness, U::unknown);
  for (const auto& entry : verdicts) EXPECT_EQ(entry.second.gold.status, Status::proved);
}

}  // namespace

namespace {
// SLV-249: Gold does not carry a declared exit yet, and says so.
// GLD-8: a [[noreturn]] declared exit has no normal exit for its POST;
// its guard question is still asked.
TEST(Gold, NoReturnDeclaredExitHasNoNormalExitToConstrain) {
  ProbeProver prover;
  std::map<std::string, Verdict> verdicts;
  auto& v = verdicts["f"];
  v.kind = Verdict::Kind::silver;
  v.provedExitType = "std::runtime_error";
  v.provedExitGuard = "true";
  ContractProbe probe{"f", std::nullopt, true};
  probe.exitGuard = "guard";
  probe.noNormalExit = true;
  gold({probe}, verdicts, prover, 1);
  EXPECT_EQ(v.gold.status, Status::nonrestricting);
  EXPECT_EQ(v.gold.detail, "POST constrains no normal exit ([[noreturn]])");
  EXPECT_EQ(prover.seen.size(), 2u);
  EXPECT_EQ(v.exitGuard, Verdict::ExitGuard::always);
}

// GLD-8: the guard question's answers: proved for every input, refuted
// and proved for none, refuted for both, or anything else.
TEST(Gold, ExitGuardAnswers) {
  using E = Verdict::ExitGuard;
  const ProofResult proved = std::vector<ProofFailure>{};
  ProofFailure f;
  f.description = kExitGuardMarker;
  const ProofResult refuted = std::vector<ProofFailure>{f};
  ProofFailure other;
  other.description = "division by zero";
  const ProofResult failed = std::vector<ProofFailure>{other};
  EXPECT_EQ(exitGuardOf(proved, refuted), E::always);
  EXPECT_EQ(exitGuardOf(refuted, proved), E::never);
  EXPECT_EQ(exitGuardOf(refuted, refuted), E::excludes);
  EXPECT_EQ(exitGuardOf(refuted, failed), E::excludes);
  EXPECT_EQ(exitGuardOf(failed, proved), E::unknown);
}
}  // namespace
