#include "Diamond.hpp"

namespace pork {
namespace {

struct Pair {
  Bodies bodies;
  bool bounded = false;
};

// Only executable bodies can supply evidence. In particular, following
// calls must cross modular boundaries, even when Silver used a contract.
std::expected<Pair, std::string> independent(const FactsMap& facts, const Evidence& verdicts,
                                             const FunctionFacts& impl, DiamondResult& report) {
  const auto& b = report.binding;
  if (!b.error.empty()) return std::unexpected(b.error);
  Pair pair;
  std::set<std::string> left, right, active;
  auto visit = [&](this auto&& self, const std::string& id, std::set<std::string>& seen,
                   const std::string& forbidden) -> std::string {
    if (id == forbidden) return "delegation between the two functions";
    if (active.contains(id)) return "recursive dependency";
    if (!seen.insert(id).second) return {};
    auto it = facts.find(id);
    if (it == facts.end()) return "missing executable body for " + id;
    const auto& f = it->second;
    if (f.replacement && id != impl.usr) return "nested or cyclic replacement contract";
    if (!f.c || !*f.c || !verdicts.contains(id) || verdicts.at(id).kind != Verdict::Kind::silver)
      return "requires independent Silver evidence for " + f.name;
    const auto& c = **f.c;
    if (!c.comparison.unsupported.empty()) return f.name + ": " + c.comparison.unsupported;
    if ((id == impl.usr || id == b.reference) && c.comparison.signature != b.signature)
      return "definition signature mismatch";
    if (&seen == &right && left.contains(id)) report.shared.insert(f.name);
    else pair.bodies.push_back(&c);
    pair.bounded |= verdicts.at(id).sizeBound != 0 || c.bounded || c.harnessBounded || c.bodyBounded;
    active.insert(id);
    for (const auto& [target, callee] : f.callees)
      if (auto why = self(target, seen, forbidden); !why.empty()) return why;
    active.erase(id);
    return {};
  };
  if (auto why = visit(impl.usr, left, b.reference); !why.empty()) return std::unexpected(why);
  if (auto why = visit(b.reference, right, impl.usr); !why.empty()) return std::unexpected(why);
  return pair;
}

enum class Stage { witness, coverage, equality };
constexpr auto gap = "reference input excluded by implementation";
constexpr auto difference = "different observable results";

struct Query {
  std::string id, setup, covered, compare;
  bool bounded, alternative;

  std::string program(Stage stage) const {
    if (stage == Stage::witness)
      return setup + "__CPROVER_assert(0, \"" + kGoldMarker + "\");\n}\n";
    if (stage == Stage::coverage)
      return setup + "__CPROVER_assert(" + covered + ", \"" + gap + "\");\n}\n";
    return setup + compare + "}\n";
  }
};

bool accept(Stage stage, const ProofResult& result, DiamondResult& d) {
  if (!result) {
    d.status = result.error().timedOut ? "timeout" : "unknown";
    d.detail = result.error().message;
    return false;
  }
  if (stage == Stage::witness && result->empty()) {
    d.domain = "empty";
    d.detail = "empty reference domain";
    return false;
  }
  for (const auto& failure : *result) {
    if (stage == Stage::witness && failure.description == kGoldMarker && failure.missingFunction.empty()) continue;
    if (stage == Stage::coverage && failure.description == gap) d.domain = "uncovered";
    if (stage == Stage::equality && failure.description == difference) d.status = "different";
    d.detail = failure.description;
    if (!failure.modelInputs.empty()) d.detail += "\n" + failure.modelInputs;
    return false;
  }
  if (stage == Stage::witness) d.domain = "nonempty";
  if (stage == Stage::coverage) d.domain = "covered";
  return true;
}

}  // namespace
}  // namespace pork
