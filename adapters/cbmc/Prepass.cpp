#include "Prepass.hpp"
#include "FloatInterval.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <set>

namespace pork {
namespace {
template<class T>
std::string choices(const std::string& name, std::string_view body) {
  std::set<T> seen;
  std::string out;
  auto add = [&](T x) {
    if (!std::isfinite(x) || !seen.insert(x).second) return;
    char buffer[64];
    auto r = std::to_chars(buffer, buffer + sizeof buffer, std::abs(x), std::chars_format::hex);
    if (r.ec != std::errc{}) return;
    if (!out.empty()) out += " || ";
    out += name + (x < 0 ? " == -0x" : " == 0x") + std::string(buffer, r.ptr);
    if constexpr (std::is_same_v<T, float>) out += 'f';
  };
  // Equality to zero admits both signs. Nothing changes the operand's bits.
  for (int i = -4; i <= 4; ++i) add(T(i));
  for (int i = -9; i <= 9; ++i) add(T(i) / T(10));
  for (T sign : {T(-1), T(1)}) {
    add(sign * std::numeric_limits<T>::denorm_min());
    add(sign * std::numeric_limits<T>::max());
  }
  // Literals are hints only. Cap the disjunction and skip line directives.
  while (!body.empty() && seen.size() < 80) {
    auto end = body.find('\n');
    auto line = body.substr(0, end);
    body.remove_prefix(end == body.npos ? body.size() : end + 1);
    if (line.starts_with('#')) continue;
    while (!line.empty() && seen.size() < 80) {
      auto i = line.find_first_of("0123456789");
      if (i == line.npos) break;
      T x{};
      auto result = std::from_chars(line.data() + i, line.data() + line.size(), x);
      bool negative = i && line[i - 1] == '-';
      line.remove_prefix(std::max(i + 1, size_t(result.ptr - line.data())));
      if (result.ec != std::errc{}) continue;
      if (negative) x = -x;
      add(x);
      add(std::nextafter(x, -std::numeric_limits<T>::infinity()));
      add(std::nextafter(x, std::numeric_limits<T>::infinity()));
    }
  }
  return "\n  __CPROVER_assume(" + out + ");";
}

std::string sampled(const std::string& p) {
  auto start = p.rfind("\nvoid pork_harness(void)\n{\n");
  auto call = p.rfind("__entry(");
  if (start == p.npos || call == p.npos || call <= start) return {};
  auto insert = p.rfind('\n', call);
  auto harness = p.substr(start, insert - start);
  std::string assumptions;
  for (auto type : {"float", "double"}) {
    std::string decl = std::string("\n  ") + type + " pork_a";
    auto entry = p.rfind("__entry(", start);
    auto body = std::string_view(p).substr(entry == p.npos ? 0 : entry, start - entry);
    for (auto pos = harness.find(decl); pos != p.npos; pos = harness.find(decl, pos + 1)) {
      auto first = pos + decl.size();
      auto end = harness.find_first_not_of("0123456789", first);
      if (end == first || end == p.npos ||
          !harness.substr(end).starts_with(std::string(" = __VERIFIER_nondet_pork_") + type + "();")) continue;
      auto name = "pork_a" + harness.substr(first, end - first);
      assumptions += type == std::string_view("float") ? choices<float>(name, body) : choices<double>(name, body);
    }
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
  if (mode_ != "samples" && (!sample || !*sample || (*sample)->empty()) && intervalProof(p)) {
    ++proved;
    return std::vector<ProofFailure>{};
  }
  auto original = rest_.prove(p);
  if (sample && confirmedSite(*sample, original)) ++confirmed;
  else ++forwarded;
  return original;
}
}  // namespace pork
