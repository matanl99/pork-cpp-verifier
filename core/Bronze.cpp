#include "Bronze.hpp"

#include <algorithm>

namespace pork {

std::map<std::string, FlowSummary> bronze(
    const FactsMap& facts, std::map<std::string, Verdict>& verdicts,
    const std::map<std::string, FlowSummary>& received, bool needSummaries) {
  if (!needSummaries && std::ranges::none_of(facts, [](const auto& item) { return item.second.declaresDepends; }))
    return {};

  std::map<std::string, FlowGraph> graphs;
  for (const auto& [usr, f] : facts)
    if (f.flow) graphs.emplace(usr, *f.flow);

  std::map<std::string, FlowSummary> flows;
  if (!graphs.empty()) {
    flows = computeFlows(graphs, received);
    findNoEffect(graphs, flows, received);
  }
  for (const auto& [usr, f] : facts) {
    Verdict& v = verdicts.at(usr);
    if (!f.declaresDepends) continue;
    // BRZ-6: ett krav i en funktion som inte är Stone (också ett felplacerat
    // krav) eller vars kropp är betrodd håller inte.
    if (v.kind == Verdict::Kind::trusted) {
      v.bronze = "the body is trusted, not analysed";
      continue;
    }
    // Ett krav utanför inledningen (konstruktorinitierare, sizeof, lambda,
    // efter en vanlig sats) läses inte av flödet: det håller inte.
    if (f.misplacedDepends) {
      v.bronze = "PORK_DEPENDS must come before all other statements";
      continue;
    }
    if (!v.isStone()) {
      v.bronze = "the function is not Stone";
      continue;
    }
    auto s = flows.find(usr);
    auto g = graphs.find(usr);
    if (s == flows.end() || g == graphs.end() || g->second.requirements.empty()) {
      v.bronze = "PORK_DEPENDS was not read";  // ska inte hända: konservativt
      continue;
    }
    v.bronze = "";
    for (const FlowRequirement& r : g->second.requirements)
      if (std::string why = checkRequirement(s->second, r); !why.empty()) {
        v.bronze = why;
        break;
      }
    // BRZ-7: en sats eller ett villkor utan verkan.
    if (v.bronze->empty() && !s->second.noEffect.empty()) {
      const std::vector<FlowNote>& n = s->second.noEffect;
      v.bronze = describe(n.front()) + " has no effect" + (n.size() > 1 ? " (+" + std::to_string(n.size() - 1) + " more)" : "");
    }
  }
  return flows;
}

}  // namespace pork
