#pragma once

// STN-131: a conditional group under a condition on the compiler that only
// provides the fixed-width integer types, as old MSVC needed:
//
//   #elif defined _MSC_VER && _MSC_VER < 1600
//   typedef __int32 int32_t;  typedef unsigned __int32 uint32_t; ...
//   #else
//   #include <stdint.h>
//
// Every branch gives the same types and limits, so it is not code chosen by
// the compiler. Plain text in, so that it can be tested without clang.

#include <cctype>
#include <string>
#include <string_view>
#include <vector>

namespace pork::stdint_group {

namespace detail {

inline std::vector<std::string> words(std::string_view s) {
  std::vector<std::string> out;
  std::size_t i = 0;
  while (i < s.size()) {
    char c = s[i];
    if (std::isspace(static_cast<unsigned char>(c))) {
      ++i;
      continue;
    }
    if (std::isalnum(static_cast<unsigned char>(c)) || c == '_') {
      std::size_t j = i;
      while (j < s.size() && (std::isalnum(static_cast<unsigned char>(s[j])) || s[j] == '_')) ++j;
      out.emplace_back(s.substr(i, j - i));
      i = j;
      continue;
    }
    out.emplace_back(1, c);
    ++i;
  }
  return out;
}

inline bool width(const std::string& n) { return n == "8" || n == "16" || n == "32" || n == "64"; }

// `typedef [signed|unsigned] __intN [u]intN_t ;`
inline bool typedefLine(const std::vector<std::string>& w) {
  std::size_t i = 0;
  if (i >= w.size() || w[i] != "typedef") return false;
  ++i;
  bool isUnsigned = false;
  if (i < w.size() && (w[i] == "unsigned" || w[i] == "signed")) isUnsigned = w[i++] == "unsigned";
  if (i >= w.size() || !w[i].starts_with("__int")) return false;
  std::string n = w[i].substr(5);
  if (!width(n)) return false;
  ++i;
  if (i >= w.size() || w[i] != (isUnsigned ? "uint" : "int") + n + "_t") return false;
  ++i;
  return i + 1 == w.size() && w[i] == ";";
}

// `#define [U]INTN_MAX _[U]IN_MAX`, `#define INTN_MIN _IN_MIN`.
inline bool limitLine(const std::vector<std::string>& w) {
  if (w.size() != 4 || w[0] != "#" || w[1] != "define") return false;
  const std::string& name = w[2];
  const std::string& value = w[3];
  for (const char* sign : {"U", ""})
    for (const char* n : {"8", "16", "32", "64"})
      for (const char* end : {"_MAX", "_MIN"}) {
        if (std::string(sign) == "U" && std::string(end) == "_MIN") continue;
        if (name == std::string(sign) + "INT" + n + end && value == "_" + std::string(sign) + "I" + n + end)
          return true;
      }
  return false;
}

inline bool includeLine(const std::vector<std::string>& w) {
  if (w.size() != 5 || w[0] != "#" || w[1] != "include" || w[2] != "<" || w[4] != ">") return false;
  return w[3] == "stdint" || w[3] == "inttypes" || w[3] == "cstdint" || w[3] == "cinttypes";
}

inline bool headerName(const std::vector<std::string>& w) {  // <stdint.h>: "stdint" "." "h"
  return w.size() == 7 && w[0] == "#" && w[1] == "include" && w[2] == "<" && w[4] == "." && w[5] == "h" &&
         w[6] == ">" && (w[3] == "stdint" || w[3] == "inttypes");
}

inline bool conditional(const std::vector<std::string>& w) {
  if (w.size() < 2 || w[0] != "#") return false;
  const std::string& d = w[1];
  return d == "if" || d == "ifdef" || d == "ifndef" || d == "elif" || d == "elifdef" || d == "elifndef" ||
         d == "else" || d == "endif";
}

}  // namespace detail

// The text of a whole group, from its `#if` line through its `#endif`.
// Comments are removed; backslash continuations joined.
inline bool fixedWidthIntegers(std::string_view text) {
  std::string clean;
  for (std::size_t i = 0; i < text.size();) {
    if (text.compare(i, 2, "//") == 0) {
      while (i < text.size() && text[i] != '\n') ++i;
      continue;
    }
    if (text.compare(i, 2, "/*") == 0) {
      std::size_t e = text.find("*/", i + 2);
      if (e == std::string_view::npos) return false;
      clean += ' ';
      i = e + 2;
      continue;
    }
    if (text[i] == '\\' && i + 1 < text.size() && text[i + 1] == '\n') {
      i += 2;
      continue;
    }
    clean += text[i++];
  }
  bool typedefs = false, includes = false;
  std::size_t i = 0;
  while (i <= clean.size()) {
    std::size_t e = clean.find('\n', i);
    if (e == std::string::npos) e = clean.size();
    std::vector<std::string> w = detail::words(std::string_view(clean).substr(i, e - i));
    i = e + 1;
    if (w.empty() || detail::conditional(w) || detail::limitLine(w)) continue;
    if (detail::typedefLine(w)) {
      typedefs = true;
      continue;
    }
    if (detail::includeLine(w) || detail::headerName(w)) {
      includes = true;
      continue;
    }
    return false;
  }
  return typedefs && includes;
}

}  // namespace pork::stdint_group
