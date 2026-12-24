#include "Prepass.hpp"

namespace pork {
namespace {
std::string sampled(const std::string& p) {
  auto start = p.rfind("\nvoid pork_harness(void)\n{\n");
  auto call = p.rfind("__entry(");
  if (start == p.npos || call == p.npos || call <= start) return {};
  auto insert = p.rfind('\n', call);
  auto harness = p.substr(start, insert - start);
  std::string assumptions;
  for (auto type : {"float", "double"}) {
    std::string decl = std::string("\n  ") + type + " pork_a";
    auto pos = harness.find(decl);
    if (pos == p.npos) continue;
    auto first = pos + decl.size();
    auto end = harness.find_first_not_of("0123456789", first);
    if (end == first || end == p.npos ||
        !harness.substr(end).starts_with(std::string(" = __VERIFIER_nondet_pork_") + type + "();")) continue;
    auto name = "pork_a" + harness.substr(first, end - first);
    assumptions += "\n  __CPROVER_assume(" + name + " == 0 || " + name + " == 1 || " + name + " == -1);";
  }
  if (assumptions.empty()) return {};
  return std::string(p).insert(insert, assumptions);
}

bool confirmedSite(const ProofResult& sample, const ProofResult& original) {
  if (!sample || !original) return false;
  for (const auto& a : *sample) {
    if (!a.line || a.file.empty() || a.proverUnwind || !a.missingFunction.empty() || modelFinding(a.description))
      continue;
    for (const auto& b : *original)
      if (a.file == b.file && a.line == b.line && a.description == b.description &&
          !b.proverUnwind && b.missingFunction.empty()) return true;
  }
  return false;
}
}  // namespace

ProofResult Prepass::prove(const std::string& p) {
  if (!isProofProgram(p)) return rest_.prove(p);
  std::optional<ProofResult> sample;
  if (probe_) {
    auto input = sampled(p);
    if (!input.empty()) {
      ++probes;
      sample = probe_->prove(input);
    }
  }
  auto original = rest_.prove(p);
  if (sample && confirmedSite(*sample, original)) ++confirmed;
  else ++forwarded;
  return original;
}
}  // namespace pork
