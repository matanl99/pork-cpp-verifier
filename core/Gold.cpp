#include "Gold.hpp"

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
  struct Target { Verdict* verdict; bool uniqueness; };
  std::vector<Target> targets;
  std::vector<bool> selected;
  for (auto& probe : probes) {
    auto& v = verdicts.at(probe.usr);
    if (v.kind != Verdict::Kind::silver) continue;
    if (!probe.program) {
      v.gold = {GoldResult::Status::unknown, "Gold needs the body of a contract helper"};
      continue;
    }
    programs.push_back(std::move(*probe.program));
    targets.push_back({&v, false});
    selected.push_back(probe.selected);
    if (!probe.uniqueness) {
      v.uniqueness = Verdict::Uniqueness::unsupported;
      continue;
    }
    programs.push_back(std::move(*probe.uniqueness));
    targets.push_back({&v, true});
    selected.push_back(probe.selected);
  }
  auto answers = runPrograms(programs, prover, jobs, selected, progress);
  using U = Verdict::Uniqueness;
  for (std::size_t i = 0; i < answers.size(); ++i) {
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
