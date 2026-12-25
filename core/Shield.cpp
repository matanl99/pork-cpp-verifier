#include "Shield.hpp"

namespace pork::shield {

namespace {
// SHD-15: a lambda of a function with external linkage has the linker
// name `Z<function>E<length>$_<N>`, and N is given in the order the
// compiler first mangles the function's lambdas, which code generation
// and the analysis need not share. With N left out, a name still says
// which function's lambda it is, and the analysis read every lambda of
// that function as part of it.
std::string unnumberedLambdas(const std::string& name) {
  std::string out;
  std::size_t i = 0;
  while (i < name.size()) {
    if (name[i] == 'E' && i + 1 < name.size() && name[i + 1] >= '0' && name[i + 1] <= '9') {
      std::size_t j = i + 1;
      while (j < name.size() && name[j] >= '0' && name[j] <= '9') ++j;
      if (j + 1 < name.size() && name[j] == '$' && name[j + 1] == '_') {
        std::size_t k = j + 2;
        while (k < name.size() && name[k] >= '0' && name[k] <= '9') ++k;
        if (k > j + 2 && std::stoul(name.substr(i + 1, j - i - 1)) == k - j) {
          out += "E$_";
          i = k;
          continue;
        }
      }
    }
    out += name[i++];
  }
  return out;
}
}  // namespace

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
      case Role::runtime: out.runtime.insert(f); break;
      default: out.gaps.insert({f, "unknown delivery role"}); break;
    }
  }
  if (out.product.empty()) out.gaps.insert({{}, "empty product"});
  return out;
}

std::optional<Level> levelOf(const Verdict& verdict) {
  if (!verdict.isStone()) return std::nullopt;
  if (!verdict.provedFor.empty()) return Level::stone;
  if (verdict.bronze && !verdict.bronze->empty()) return Level::stone;
  if (verdict.kind == Verdict::Kind::silver) {
    if (verdict.gold.status != GoldResult::Status::proved) return Level::silver;
    return verdict.diamond && verdict.diamond->proved ? Level::diamond : Level::gold;
  }
  return verdict.bronze ? Level::bronze : Level::stone;
}

bool languageSupport(const std::string& s) {
  for (const char* prefix : {"__cxa_", "_Unwind_", "_Znwm", "_Znam", "_ZdlPv", "_ZdaPv"})
    if (s.starts_with(prefix)) return true;
  // Copies and zeroing of objects (as pork's runtime supplies them without a
  // C library), and the 128-bit integer division of libgcc.
  static const std::set<std::string> emitted{"__gxx_personality_v0", "_ZSt9terminatev", "__clang_call_terminate",
                                             "memcpy", "memmove", "memset", "__divti3", "__udivti3",
                                             "__modti3", "__umodti3"};
  return emitted.contains(s);
}

Assessment assess(const Inventory& inventory, const std::vector<Evidence>& results) {
  Assessment out;
  std::vector<Function> keys;
  for (const auto& result : results) keys.push_back(result.function);
  out.coverage = checkCoverage(inventory, keys);
  if (!out.coverage.complete()) return out;

  for (const auto& result : results) {
    const auto& key = result.function;
    if (!out.coverage.product.contains(key)) continue;
    out.evidence.emplace(key, result);
    if (!result.unlisted.empty()) {
      out.unlisted.emplace(key, result.unlisted);
      out.unverified.insert(key);
      continue;
    }
    // A trusted body is not analysed: whoever delivers it vouches for what
    // it calls too (SHD-6).
    if (result.verdict.kind == Verdict::Kind::trusted) {
      out.trusted.insert(key);
      continue;
    }
    // SHD-15, class 2: a library call is covered when the analysis saw it,
    // since the function's verdict then rests on what covers the callee.
    // Only a call it did not see is listed: a function that is not Stone
    // has no level anyway, for the reason its verdict gives.
    std::vector<std::string> outside;
    std::set<std::string> seen;
    for (const auto& a : result.analysedCalls) seen.insert(unnumberedLambdas(a));
    for (const auto& r : result.references)
      if (!languageSupport(r) && !result.analysedCalls.contains(r) && !seen.contains(unnumberedLambdas(r)))
        outside.push_back(r);
    if (!outside.empty()) out.uncovered.emplace(key, std::move(outside));
    auto level = out.uncovered.contains(key) ? std::nullopt : levelOf(result.verdict);
    if (!level) {
      out.unverified.insert(key);
      continue;
    }
    if (!out.level || *level < *out.level) {
      out.level = level;
      out.limiting.clear();
    }
    if (level == out.level) out.limiting.insert(key);
  }
  // The runtime's proofs are Silver: never Gold or Diamond, and limiting
  // when the product's own functions reach Gold.
  for (const auto& f : out.coverage.runtime) {
    if (!out.level || Level::silver < *out.level) {
      out.level = Level::silver;
      out.limiting.clear();
    }
    if (out.level == Level::silver) out.limiting.insert(f);
  }
  if (!out.unverified.empty()) {
    out.level.reset();
    out.limiting.clear();
  }
  return out;
}

}  // namespace pork::shield
