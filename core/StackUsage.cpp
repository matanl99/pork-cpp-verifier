#include "StackUsage.hpp"

#include <algorithm>
#include <charconv>

namespace pork {

namespace {

bool digits(std::string_view s) {
  return !s.empty() && std::ranges::all_of(s, [](char c) { return c >= '0' && c <= '9'; });
}

// A mangled name or a C identifier: no spaces, parentheses or colons, which
// GCC's demangled form has (`int f(int)`, `ns::f`).
bool linkName(std::string_view s) {
  // A byte with the high bit set is part of a UTF-8 identifier, which clang
  // keeps as it is in the mangled name (_Z6längdi).
  return !s.empty() && std::ranges::all_of(s, [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '$' ||
           c == '.' || (c & 0x80) != 0;
  });
}

// `<file>:<line>:<name>\t<bytes>\t<qualifier>`: the reason it is not, or
// nothing, with the name, size and whether the qualifier is `static`.
struct Line {
  std::string_view name;
  std::uint64_t bytes = 0;
  bool isStatic = true;
};

std::optional<std::string> parse(std::string_view text, Line& out) {
  std::size_t t1 = text.find('\t');
  std::size_t t2 = t1 == std::string_view::npos ? t1 : text.find('\t', t1 + 1);
  if (t2 == std::string_view::npos || text.find('\t', t2 + 1) != std::string_view::npos)
    return "not three tab-separated fields";
  std::string_view place = text.substr(0, t1);
  std::string_view size = text.substr(t1 + 1, t2 - t1 - 1);
  std::string_view qualifier = text.substr(t2 + 1);
  std::size_t c2 = place.rfind(':');
  if (c2 == std::string_view::npos || c2 == 0) return "no <file>:<line>:<name>";
  std::size_t c1 = place.rfind(':', c2 - 1);
  if (c1 == std::string_view::npos || c1 == 0) return "no <file>:<line>:<name>";
  std::string_view name = place.substr(c2 + 1);
  std::string_view line = place.substr(c1 + 1, c2 - c1 - 1);
  if (!linkName(name) || !digits(line)) return "not clang's form (GCC's has a column and a demangled name)";
  // GCC: `<file>:<line>:<column>:<name>`, here line would be the column.
  std::size_t c0 = place.rfind(':', c1 - 1);
  if (c0 != std::string_view::npos && digits(place.substr(c0 + 1, c1 - c0 - 1)))
    return "not clang's form (GCC's has a column and a demangled name)";
  if (!digits(size)) return "the size is not a number";
  std::uint64_t bytes = 0;
  auto [end, ec] = std::from_chars(size.data(), size.data() + size.size(), bytes);
  if (ec != std::errc{} || end != size.data() + size.size()) return "the size does not fit in 64 bits";
  if (qualifier != "static" && qualifier != "dynamic" && qualifier != "dynamic,bounded")
    return "the qualifier is not static, dynamic or dynamic,bounded";
  out = Line{name, bytes, qualifier == "static"};
  return std::nullopt;
}

}  // namespace

std::optional<StackUsageError> addStackUsage(StackFrames& frames, std::string_view text, const std::string& file) {
  unsigned number = 0;
  while (!text.empty()) {
    std::size_t eol = text.find('\n');
    std::string_view line = text.substr(0, eol);
    text = eol == std::string_view::npos ? std::string_view{} : text.substr(eol + 1);
    ++number;
    if (line.ends_with('\r')) line.remove_suffix(1);
    if (line.empty()) continue;
    Line parsed;
    if (std::optional<std::string> why = parse(line, parsed)) return StackUsageError{file, number, *why};
    auto [it, fresh] = frames.try_emplace(std::string(parsed.name), StackFrame{parsed.bytes, parsed.isStatic});
    if (!fresh) {
      it->second.bytes = std::max(it->second.bytes, parsed.bytes);
      it->second.known = it->second.known && parsed.isStatic;
    }
  }
  return std::nullopt;
}

FunctionFrame frameOf(const StackFrames& frames, const std::vector<std::string>& linkNames) {
  FunctionFrame result;
  for (const std::string& name : linkNames) {
    auto it = frames.find(name);
    if (it == frames.end()) continue;
    if (!it->second.known) return FunctionFrame{FrameState::unknown, 0};
    result.state = FrameState::present;
    result.bytes = std::max(result.bytes, it->second.bytes);
  }
  return result;
}

void mergeStackGraph(StackGraph& into, StackGraph&& unit) {
  for (auto& [usr, node] : unit) {
    auto [it, fresh] = into.try_emplace(usr, std::move(node));
    if (fresh) continue;
    StackNode& have = it->second;
    if (!have.defined && node.defined) {
      have.defined = true;
      have.calls = std::move(node.calls);
    }
    for (std::string& n : node.linkNames)
      if (std::ranges::find(have.linkNames, n) == have.linkNames.end()) have.linkNames.push_back(std::move(n));
  }
}

}  // namespace pork
