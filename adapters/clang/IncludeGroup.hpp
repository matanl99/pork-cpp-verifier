#pragma once

// STN-131: a conditional group under a condition on the compiler whose
// branches only include headers that the file includes again right after it:
//
//   #ifndef _MSC_VER
//   #include <string>
//   #endif
//   #include <string>
//
// When every header has an include guard or #pragma once, every branch gives
// the same text as the includes after the group alone, so the group is not
// code chosen by the compiler. Plain text in, so that it can be tested
// without clang; whether the headers are guarded is the caller's question.

#include <cctype>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pork::include_group {

namespace detail {

// A line without its `//` comment, trimmed. nullopt: a block comment or a
// line continuation, which this narrow form does not read.
inline std::optional<std::string_view> clean(std::string_view line) {
  if (line.find("/*") != std::string_view::npos) return std::nullopt;
  if (std::size_t c = line.find("//"); c != std::string_view::npos) line = line.substr(0, c);
  while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.remove_suffix(1);
  while (!line.empty() && std::isspace(static_cast<unsigned char>(line.front()))) line.remove_prefix(1);
  if (!line.empty() && line.back() == '\\') return std::nullopt;
  return line;
}

// The directive's name after `#` (`include`, `ifndef`), or "" for a line
// that is no directive.
inline std::string_view directive(std::string_view line) {
  if (line.empty() || line.front() != '#') return {};
  line.remove_prefix(1);
  while (!line.empty() && std::isspace(static_cast<unsigned char>(line.front()))) line.remove_prefix(1);
  std::size_t n = 0;
  while (n < line.size() && std::isalpha(static_cast<unsigned char>(line[n]))) ++n;
  return line.substr(0, n);
}

// `#include <name>` or `#include "name"`: the header name with its
// delimiters, as spelled. nullopt for any other line.
inline std::optional<std::string> header(std::string_view line) {
  if (directive(line) != "include") return std::nullopt;
  std::size_t at = line.find("include") + 7;
  std::string_view rest = line.substr(at);
  while (!rest.empty() && std::isspace(static_cast<unsigned char>(rest.front()))) rest.remove_prefix(1);
  if (rest.size() < 3) return std::nullopt;
  char close = rest.front() == '<' ? '>' : rest.front() == '"' ? '"' : '\0';
  if (close == '\0' || rest.back() != close) return std::nullopt;
  if (rest.substr(1, rest.size() - 2).find_first_of("<>\"") != std::string_view::npos) return std::nullopt;
  return std::string(rest);
}

inline std::vector<std::string_view> lines(std::string_view text) {
  std::vector<std::string_view> out;
  std::size_t i = 0;
  while (i <= text.size()) {
    std::size_t e = text.find('\n', i);
    if (e == std::string_view::npos) e = text.size();
    out.push_back(text.substr(i, e - i));
    i = e + 1;
  }
  return out;
}

}  // namespace detail

// The header names a group includes, branch by branch, when it is of this
// form: `group` is its text from the `#if` line through the `#endif` line,
// `after` the text after it. Every branch holds only `#include` lines (and
// empty lines and `//` comments), and the lines right after the group,
// before anything else, include the headers of every branch again, in the
// same order. nullopt otherwise.
inline std::optional<std::vector<std::vector<std::string>>> repeated(std::string_view group, std::string_view after) {
  std::vector<std::vector<std::string>> branches;
  std::vector<std::string_view> ls = detail::lines(group);
  while (!ls.empty() && ls.back().empty()) ls.pop_back();
  if (ls.size() < 2) return std::nullopt;
  for (std::size_t k = 0; k < ls.size(); ++k) {
    std::optional<std::string_view> line = detail::clean(ls[k]);
    if (!line) return std::nullopt;
    std::string_view d = detail::directive(*line);
    bool first = k == 0, last = k + 1 == ls.size();
    if (first || d == "else" || d == "elif" || d == "elifdef" || d == "elifndef") {
      if (first != (d == "if" || d == "ifdef" || d == "ifndef")) return std::nullopt;
      branches.emplace_back();
      continue;
    }
    if (last) {
      if (d != "endif") return std::nullopt;
      continue;
    }
    if (line->empty()) continue;
    std::optional<std::string> h = detail::header(*line);
    if (!h) return std::nullopt;
    branches.back().push_back(std::move(*h));
  }
  std::vector<std::string> again;
  std::vector<std::string_view> rest = detail::lines(after);
  for (std::size_t k = 0; k < rest.size(); ++k) {
    std::optional<std::string_view> line = detail::clean(rest[k]);
    if (!line) break;
    if (line->empty()) continue;
    std::optional<std::string> h = detail::header(*line);
    if (!h) break;
    again.push_back(std::move(*h));
  }
  bool any = false;
  for (const std::vector<std::string>& b : branches) {
    if (b.size() > again.size()) return std::nullopt;
    for (std::size_t k = 0; k < b.size(); ++k)
      if (b[k] != again[k]) return std::nullopt;
    any = any || !b.empty();
  }
  if (!any) return std::nullopt;
  return branches;
}

}  // namespace pork::include_group
