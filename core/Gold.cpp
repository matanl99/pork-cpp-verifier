#include "Gold.hpp"

#include "Levels.hpp"

namespace pork {

GoldResult checkGold(const ProofResult& result) {
  using Status = GoldResult::Status;
  if (!result)
    return {result.error().notRun ? Status::notRun : Status::unknown, result.error().message};
  if (result->empty()) return {Status::nonrestricting, "POST excludes no output in the model"};
  for (const auto& failure : *result)
    if (failure.description != kGoldMarker || !failure.missingFunction.empty())
      return {Status::unknown, "another check failed in the Gold query (" + failure.description + ")"};
  return {Status::proved};
}

void gold(std::vector<ContractProbe> probes, std::map<std::string, Verdict>& verdicts, IProver& prover,
          unsigned jobs, const ProofProgress& progress) {
  std::vector<std::string> programs;
  struct Target { Verdict* verdict; bool uniqueness; const ContractProbe* probe; };
  std::vector<Target> targets;
  std::vector<bool> selected;
  for (auto& probe : probes) {
    auto& v = verdicts.at(probe.usr);
    if (v.kind != Verdict::Kind::silver) continue;
    // SLV-249: the first version does not carry a declared exit into Gold.
    if (!v.provedExitType.empty()) {
      v.gold = {GoldResult::Status::unknown,
                std::string(levelTitle(LevelName::gold)) + " does not cover a declared exceptional exit yet (SLV-249)"};
      continue;
    }
    if (!probe.program) {
      v.gold = {GoldResult::Status::unknown,
                std::string(levelTitle(LevelName::gold)) + " needs the body of a contract helper"};
      continue;
    }
    programs.push_back(std::move(*probe.program));
    targets.push_back({&v, false, &probe});
    selected.push_back(probe.selected);
    if (!probe.uniqueness) {
      v.uniqueness = Verdict::Uniqueness::unsupported;
      continue;
    }
    programs.push_back(std::move(*probe.uniqueness));
    targets.push_back({&v, true, &probe});
    selected.push_back(probe.selected);
  }
  auto answers = runPrograms(programs, prover, jobs, selected, progress);
  using U = Verdict::Uniqueness;
  for (std::size_t i = 0; i < answers.size(); ++i) {
    const auto& probe = *targets[i].probe;
    const auto& domain = probe.proofDomain;
    auto& owner = *targets[i].verdict;
    // A witness outside a restricted Silver proof cannot support Gold.
    // Always try the full question first. Never weaken a uniqueness
    // counterexample to a claim about all inputs.
    const bool limit = !answers[i] && hitLimit(answers[i].error());
    const bool scopedWitness = !owner.provedFor.empty() && !targets[i].uniqueness &&
                               checkGold(answers[i]).status == GoldResult::Status::proved;
    if (!domain.empty() && (scopedWitness || limit)) {
      auto retry = runPrograms({kApplyProofBound + programs[i]}, prover, 1, {selected[i]}, {}).front();
      if (!targets[i].uniqueness && checkGold(retry).status == GoldResult::Status::proved)
        owner.provedFor = domain;
      if (targets[i].uniqueness && retry && retry->empty()) owner.provedFor = domain;
      describeBoundRetry(retry, domain);
      if (targets[i].uniqueness && !retry && !retry.error().notRun)
        owner.notes.push_back({probe.line, probe.column, "POST uniqueness check failed. " + retry.error().message});
      answers[i] = std::move(retry);
    }
    if (!targets[i].uniqueness) {
      targets[i].verdict->gold = checkGold(answers[i]);
      continue;
    }
    const auto& answer = answers[i];
    auto& v = *targets[i].verdict;
    v.uniqueness = U::unknown;
    if (!answer) {
      if (answer.error().notRun) v.uniqueness = U::notRun;
    } else if (answer->empty()) {
      v.uniqueness = U::unique;
    } else if (answer->size() == 1 && answer->front().description == kUniqueMarker &&
               answer->front().missingFunction.empty()) {
      v.uniqueness = U::multiple;
      v.uniquenessWitness = answer->front().modelInputs;
    }
  }
}

}  // namespace pork
