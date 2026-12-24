#include "Stone.hpp"

#include "Classify.hpp"
#include "Reasons.hpp"

#include <algorithm>
#include <utility>

namespace pork {

namespace {
// A forwarded parameter needs a C string if the receiving parameter does.
// Iterate to a fixed point before adding one requirement per parameter name.
void propagateCStringParams(FactsMap& facts) {
  for (bool changed = true; changed;) {
    changed = false;
    for (auto& [usr, f] : facts)
      for (const FunctionFacts::CStringForward& fw : f.cStringForwards) {
        auto it = facts.find(fw.usr);
        if (it == facts.end() || !it->second.cStringParams.contains(fw.index)) continue;
        if (f.cStringParams.emplace(fw.param, fw.name).second) changed = true;
      }
  }
  for (auto& [usr, f] : facts)
    if (!f.local)
      for (const auto& [index, name] : f.cStringParams) {
        // the elements of a parameter pack share its name: one requirement
        std::string r = "C string '" + name + "'";
        if (std::ranges::find(f.requirements, r) == f.requirements.end()) f.requirements.push_back(std::move(r));
      }
}

}  // namespace

std::map<std::string, Verdict> stone(FactsMap& facts, const TrustList& trust,
                                     const std::vector<std::string>& hiddenCode,
                                     std::string* reasonsOut) {
  propagateCStringParams(facts);
  auto verdicts = classify(facts, trust, hiddenCode);
  if (reasonsOut) *reasonsOut = reasonsJson(facts, verdicts, trust, hiddenCode);
  return verdicts;
}

}  // namespace pork
