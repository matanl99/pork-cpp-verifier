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

using Bytes = std::set<unsigned>;

Bytes alphabet(std::string_view entry) {
  Bytes bytes{0, 9, 10, 13, 32, '0', '9', ',', '/', ':', '<', '>', '&', 'a', 128, 195, 255};
  // Every integer boundary k splits the unsigned byte space at k and
  // k+1. Split signed and unsigned order at 128. Keep both ends of each
  // resulting interval. Numeric uses can still distinguish its interior.
  Bytes cuts{0, 128, 256};
  while (!entry.empty() && cuts.size() < 48) {
    auto end = entry.find('\n');
    auto line = entry.substr(0, end);
    entry.remove_prefix(end == entry.npos ? entry.size() : end + 1);
    if (line.starts_with('#') || line.find_first_of("<>=!-") == line.npos) continue;
    // Ignore diagnostic strings and identifiers (line numbers, generated
    // names). Constants in arithmetic also help when a digit is used twice.
    while (!line.empty() && cuts.size() < 48) {
      auto i = line.find_first_of("0123456789\"");
      if (i == line.npos) break;
      if (line[i] == '"') {
        auto close = line.find('"', i + 1);
        if (close == line.npos) break;
        line.remove_prefix(close + 1);
        continue;
      }
      int value{};
      auto result = std::from_chars(line.data() + i, line.data() + line.size(), value);
      bool generated = i && std::string_view("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_").contains(line[i-1]);
      bool negative = i && line[i-1] == '-';
      line.remove_prefix(result.ptr - line.data());
      if (generated || result.ec != std::errc{} || value > 255 || (negative && value > 128)) continue;
      unsigned k = negative && value ? 256 - value : value;
      cuts.insert(k);
      cuts.insert(k + 1);
    }
  }
  for (unsigned cut : cuts) {
    if (cut < 256) bytes.insert(cut);
    if (cut) bytes.insert(cut - 1);
  }
  return bytes;
}

std::set<unsigned> lengths(std::string_view entry) {
  using View = std::string_view;
  constexpr View digits = "0123456789";
  constexpr View id = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789";
  std::set<unsigned> sizes{0, 1, 2, 4, 8};
  auto add = [&](View number) {
    unsigned k{};
    if (number.empty()) return;
    auto r = std::from_chars(number.data(), number.data() + number.size(), k);
    if (r.ec != std::errc{} || r.ptr != number.data() + number.size() || k >= 65536) return;
    if (k) sizes.insert(k - 1);
    sizes.insert(k);
    sizes.insert(k + 1);
  };
  auto strip = [](View& s, View suffix) {
    if (!s.ends_with(suffix)) return false;
    s.remove_suffix(suffix.size());
    return true;
  };
  for (auto at = entry.find(".size"); at != entry.npos && sizes.size() < 32; at = entry.find(".size", at + 5)) {
    View left = entry.substr(0, at), right = entry.substr(at + 5);
    // The translator emits (s).size, (*s).size or s.size. Consume the
    // receiver before inspecting a literal on the left of the comparison.
    bool paren = strip(left, ")");
    left = left.substr(0, left.find_last_not_of(id) + 1);
    if (paren && !strip(left, "(*") && !strip(left, "(")) left = {};
    while (right.starts_with(')')) right.remove_prefix(1);
    for (View op : {" == ", " != ", " < ", " > ", " <= ", " >= "}) {
      if (right.starts_with(op)) {
        auto n = right.substr(op.size());
        while (n.starts_with('(')) {
          if (n.starts_with("(unsigned long)")) n.remove_prefix(View("(unsigned long)").size());
          else n.remove_prefix(1);
        }
        add(n.substr(0, n.find_first_not_of(digits)));
      }
      if (!strip(left, op)) continue;
      while (strip(left, ")")) {}
      while (strip(left, "l") || strip(left, "u")) {}
      auto first = left.find_last_not_of(digits) + 1;
      if (!first || !id.contains(left[first - 1])) add(left.substr(first));
      break;
    }
  }
  return sizes;
}

// Restrict only storage initialized by the harness. In particular never
// dereference a view at size() or add a synthetic terminator.
std::string strings(std::string_view harness, std::string_view entry) {
  std::string out;
  for (auto prefix : {"\n  struct v_std__basic_string_char__", "\n  struct p_std__basic_string_view_char__"}) {
    for (auto at = harness.find(prefix); at != harness.npos; at = harness.find(prefix, at + 1)) {
      auto decl = harness.substr(at + 1);
      decl = decl.substr(0, decl.find('\n'));
      auto begin = decl.find(" pork_a");
      if (begin == decl.npos) continue;
      auto end = decl.find_first_not_of("0123456789", begin + 7);
      if (end == decl.npos || end == begin + 7 || !decl.substr(end).starts_with(" = __VERIFIER_nondet_")) continue;
      std::string name(decl.substr(begin + 1, end - begin - 1));
      if (!harness.contains("__CPROVER_assume(" + name + ".size <= PORK_BOUND);")) continue;
      if (decl.contains("string_view") && !harness.contains(name + ".data = " + name + "__data.v;")) continue;
      out += "\n  __CPROVER_assume(0";
      for (auto n : lengths(entry)) out += " || " + name + ".size == " + std::to_string(n) + "ul";
      out += ");";
      auto bytes = alphabet(entry);
      // Independent symbolic choices at both ends, including the final
      // byte of longer inputs. Middle bytes beyond the prefix remain free.
      for (std::string index : {"0ul", "1ul", "last"}) {
        auto guard = index == "last" ? "2ul" : index;
        if (index == "last") index = name + ".size - 1ul";
        out += "\n  __CPROVER_assume(" + name + ".size <= " + guard;
        for (auto b : bytes)
          out += " || (unsigned char)" + name + ".data[" + index + "] == " + std::to_string(b);
        out += ");";
      }
    }
  }
  return out;
}

std::string sampled(const std::string& p) {
  auto start = p.rfind("\nvoid pork_harness(void)\n{\n");
  auto call = p.rfind("__entry(");
  if (start == p.npos || call == p.npos || call <= start) return {};
  auto insert = p.rfind('\n', call);
  auto harness = p.substr(start, insert - start);
  auto entry = p.rfind("__entry(", start);
  auto body = std::string_view(p).substr(entry == p.npos ? 0 : entry, start - entry);
  std::string assumptions = strings(harness, body);
  for (auto type : {"float", "double"}) {
    std::string decl = std::string("\n  ") + type + " pork_a";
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
    std::lock_guard lock(intervalMutex_);
    byIntervals_.insert(p);
    return std::vector<ProofFailure>{};
  }
  auto original = rest_.prove(p);
  if (sample && confirmedSite(*sample, original)) ++confirmed;
  else ++forwarded;
  return original;
}
}  // namespace pork
