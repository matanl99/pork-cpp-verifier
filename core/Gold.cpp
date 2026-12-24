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
  std::vector<Verdict*> targets;
  std::vector<bool> selected;
  for (auto& probe : probes) {
    auto& v = verdicts.at(probe.usr);
    if (v.kind != Verdict::Kind::silver) continue;
    if (!probe.program) {
      v.gold = {GoldResult::Status::unknown, "Gold needs the body of a contract helper"};
      continue;
    }
    programs.push_back(std::move(*probe.program));
    targets.push_back(&v);
    selected.push_back(probe.selected);
  }
  auto answers = runPrograms(programs, prover, jobs, selected, progress);
  for (std::size_t i = 0; i < answers.size(); ++i) targets[i]->gold = checkGold(answers[i]);
}

}  // namespace pork
