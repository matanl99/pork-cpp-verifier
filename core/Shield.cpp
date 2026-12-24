#include "Shield.hpp"

namespace pork::shield {

Coverage checkCoverage(const Inventory& inventory, const std::vector<Function>& analyzed) {
  Coverage out;
  out.artifact = inventory.artifact;
  if (out.artifact.empty()) out.gaps.insert({{}, "missing artifact identity"});
  if (!inventory.complete) out.gaps.insert({{}, "incomplete delivery inventory"});

  std::map<Function, unsigned> counts;
  for (const auto& f : analyzed) ++counts[f];
  std::set<Function> seen;
  std::map<std::string, std::string> builds;
  for (const auto& [f, role] : inventory.items) {
    if (f.object.empty() || f.build.empty() || f.usr.empty())
      out.gaps.insert({f, "incomplete function identity"});
    if (!seen.insert(f).second) out.gaps.insert({f, "duplicate inventory entry"});
    auto [it, fresh] = builds.emplace(f.object, f.build);
    if (!fresh && it->second != f.build)
      out.gaps.insert({{f.object, {}, {}}, "conflicting build identities"});
    switch (role) {
      case Role::product:
        out.product.insert(f);
        if (!counts.contains(f)) out.gaps.insert({f, "missing analysis"});
        else if (counts.at(f) != 1) out.gaps.insert({f, "ambiguous analysis"});
        break;
      case Role::specification: out.specification.insert(f); break;
      case Role::external: out.external.insert(f); break;
      default: out.gaps.insert({f, "unknown delivery role"}); break;
    }
  }
  if (out.product.empty()) out.gaps.insert({{}, "empty product"});
  return out;
}

}  // namespace pork::shield
