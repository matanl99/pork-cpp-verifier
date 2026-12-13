#pragma once

// STN-194: `_MSC_VER` beside `_WIN32` in a disjunction.
//
//   #if defined(_MSC_VER) || defined(_WIN32) || defined(__CYGWIN__)
//
// Only compilers for Windows targets define _MSC_VER (MSVC, clang-cl, clang
// with a *-windows-msvc target), and they all define _WIN32. So when
// `defined(_WIN32)` is itself a term of the top-level disjunction, the
// `defined(_MSC_VER)` terms change nothing: the condition is the rest, a
// condition on the platform, which the compile command decides. Plain text
// in, so that it can be tested without clang.

#include <cctype>
#include <string>
#include <string_view>
#include <vector>

namespace pork::windows_condition {

namespace detail {

inline std::string_view trim(std::string_view s) {
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
  return s;
}

// Without comments; `ok` is false when a comment does not close or the
// text has a string or character literal.
inline std::string withoutComments(std::string_view s, bool& ok) {
  std::string out;
  ok = true;
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '/' && i + 1 < s.size() && s[i + 1] == '/') break;
    if (s[i] == '/' && i + 1 < s.size() && s[i + 1] == '*') {
      std::size_t e = s.find("*/", i + 2);
      if (e == std::string_view::npos) {
        ok = false;
        return {};
      }
      out += ' ';
      i = e + 1;
      continue;
    }
    if (s[i] == '"' || s[i] == '\'') {
      ok = false;
      return {};
    }
    out += s[i];
  }
  return out;
}

// The parentheses around all of `s`, if one pair encloses it.
inline std::string_view unwrap(std::string_view s) {
  for (;;) {
    s = trim(s);
    if (s.size() < 2 || s.front() != '(' || s.back() != ')') return s;
    int depth = 0;
    for (std::size_t i = 0; i < s.size(); ++i) {
      if (s[i] == '(') ++depth;
      if (s[i] == ')' && --depth == 0 && i + 1 != s.size()) return s;
    }
    s = s.substr(1, s.size() - 2);
  }
}

// The operands of the top-level `||`; empty when parentheses do not match.
inline std::vector<std::string_view> disjuncts(std::string_view s) {
  std::vector<std::string_view> out;
  int depth = 0;
  std::size_t from = 0;
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '(') ++depth;
    if (s[i] == ')' && --depth < 0) return {};
    if (depth == 0 && s[i] == '|' && i + 1 < s.size() && s[i + 1] == '|') {
      out.push_back(s.substr(from, i - from));
      from = i + 2;
      ++i;
    }
  }
  if (depth != 0) return {};
  out.push_back(s.substr(from));
  return out;
}

// `defined(NAME)`, `defined NAME` or `defined ( NAME )`, exactly.
inline bool definedTerm(std::string_view term, std::string_view name) {
  term = unwrap(term);
  if (!term.starts_with("defined") || term.size() == 7 ||
      (term[7] != '(' && !std::isspace(static_cast<unsigned char>(term[7]))))
    return false;
  term = trim(term.substr(7));
  if (!term.empty() && term.front() == '(') {
    if (term.back() != ')') return false;
    term = trim(term.substr(1, term.size() - 2));
  }
  return term == name;
}

}  // namespace detail

// The condition of an `#if` or `#elif` (the expression, after the keyword)
// with the `defined(_MSC_VER)` terms taken out when `defined(_WIN32)` is a
// term of the same top-level disjunction; otherwise the condition as it is.
inline std::string platformPart(std::string_view condition) {
  bool ok = false;
  std::string text = detail::withoutComments(condition, ok);
  if (!ok) return std::string(condition);
  std::vector<std::string_view> terms = detail::disjuncts(detail::unwrap(text));
  bool win32 = false, msvc = false;
  for (std::string_view t : terms) {
    win32 = win32 || detail::definedTerm(t, "_WIN32");
    msvc = msvc || detail::definedTerm(t, "_MSC_VER");
  }
  if (!win32 || !msvc) return std::string(condition);
  std::string out;
  for (std::string_view t : terms) {
    if (detail::definedTerm(t, "_MSC_VER")) continue;
    if (!out.empty()) out += " || ";
    out += detail::trim(t);
  }
  return out;
}

}  // namespace pork::windows_condition
