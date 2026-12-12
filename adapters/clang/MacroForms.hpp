#pragma once

// STN-182: the forms of a macro defined under a condition on the compiler
// (STN-131) that give the same program in every branch. Plain text in, so
// that the forms can be tested without clang: a definition as written after
// `#define`, the branches not taken included.

#include <cctype>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace pork::macro_forms {

struct Definition {
  std::string name;
  std::optional<std::vector<std::string>> params;  // nullopt: object-like
  std::vector<std::string> body;                   // tokens
};

// Tokens: identifiers, numbers, string and character literals, `::`, and
// single punctuation characters. nullopt for text it cannot read.
inline std::optional<std::vector<std::string>> tokens(std::string_view s) {
  std::vector<std::string> out;
  std::size_t i = 0;
  auto ident = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
  while (i < s.size()) {
    char c = s[i];
    if (std::isspace(static_cast<unsigned char>(c))) {
      ++i;
      continue;
    }
    if (c == '/' && i + 1 < s.size() && (s[i + 1] == '/' || s[i + 1] == '*')) {
      if (s[i + 1] == '/') break;
      std::size_t end = s.find("*/", i + 2);
      if (end == std::string_view::npos) return std::nullopt;
      i = end + 2;
      continue;
    }
    if (ident(c)) {
      std::size_t j = i;
      while (j < s.size() && ident(s[j])) ++j;
      out.emplace_back(s.substr(i, j - i));
      i = j;
      continue;
    }
    if (c == '"' || c == '\'') {
      std::size_t j = i + 1;
      while (j < s.size() && s[j] != c) j += s[j] == '\\' ? 2 : 1;
      if (j >= s.size()) return std::nullopt;
      out.emplace_back(s.substr(i, j + 1 - i));
      i = j + 1;
      continue;
    }
    if (c == ':' && i + 1 < s.size() && s[i + 1] == ':') {
      out.emplace_back("::");
      i += 2;
      continue;
    }
    if (c == '#' || c == '\\') return std::nullopt;  // stringizing, pasting, stray continuation
    out.emplace_back(1, c);
    ++i;
  }
  return out;
}

// "NAME body" or "NAME(a, b) body" (no space before the parenthesis).
inline std::optional<Definition> parse(std::string_view text) {
  std::size_t i = 0;
  while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i]))) ++i;
  std::size_t j = i;
  while (j < text.size() && (std::isalnum(static_cast<unsigned char>(text[j])) || text[j] == '_')) ++j;
  if (j == i) return std::nullopt;
  Definition d;
  d.name = std::string(text.substr(i, j - i));
  if (j < text.size() && text[j] == '(') {
    std::size_t close = text.find(')', j);
    if (close == std::string_view::npos) return std::nullopt;
    auto ps = tokens(text.substr(j + 1, close - j - 1));
    if (!ps) return std::nullopt;
    std::vector<std::string> params;
    for (std::size_t k = 0; k < ps->size(); ++k) {
      if (k % 2 == 1) {
        if ((*ps)[k] != ",") return std::nullopt;
        continue;
      }
      if (!std::isalpha(static_cast<unsigned char>((*ps)[k][0])) && (*ps)[k][0] != '_') return std::nullopt;
      params.push_back((*ps)[k]);
    }
    d.params = std::move(params);
    j = close + 1;
  }
  auto body = tokens(text.substr(j));
  if (!body) return std::nullopt;
  d.body = std::move(*body);
  return d;
}

namespace detail {

inline bool stringLiteral(const std::string& t) { return !t.empty() && t[0] == '"'; }

inline std::string bare(std::string n) {  // __always_inline__ -> always_inline
  if (n.size() > 4 && n.starts_with("__") && n.ends_with("__")) n = n.substr(2, n.size() - 4);
  return n;
}

// `( "text" , ... )` at i, only string literals; i moves past it.
inline bool stringArgs(const std::vector<std::string>& t, std::size_t& i) {
  if (i >= t.size() || t[i] != "(") return true;  // none
  ++i;
  bool want = true;
  while (i < t.size() && t[i] != ")") {
    if (want ? !stringLiteral(t[i]) : t[i] != ",") return false;
    want = !want;
    ++i;
  }
  if (i >= t.size()) return false;
  ++i;
  return true;
}

// Attributes that change no meaning and promise nothing about the program.
inline bool harmlessAttribute(const std::string& ns, const std::string& name) {
  static const std::set<std::string> plain{"always_inline", "noinline", "visibility", "cold", "hot", "used",
                                           "unused", "warn_unused_result", "deprecated", "dllexport", "dllimport"};
  std::string n = bare(name);
  if (ns.empty()) return n == "nodiscard" || n == "maybe_unused" || n == "deprecated";
  if (ns == "clang") return n == "lifetimebound";
  if (ns == "gnu" || ns == "__gnu__") return plain.contains(n);
  if (ns == "msvc") return n == "forceinline" || n == "noinline";
  return false;
}

}  // namespace detail

enum class Form { attributes, hint, other };

struct Shape {
  Form form = Form::other;
  bool constexprInSome = false;  // `constexpr` in some branch
  bool layoutInSome = false;     // `[[no_unique_address]]` in some branch
};

namespace detail {
// [[no_unique_address]] (also msvc::): changes no behaviour, only the layout
// (sizeof, whether two members share an address). Allowed only where the
// caller asks for it and then checks that the layout is not observed.
inline bool layoutAttribute(const std::string& ns, const std::string& name) {
  std::string n = bare(name);
  return (ns.empty() || ns == "msvc") && n == "no_unique_address";
}
}  // namespace detail

// Empty, or only `inline`, `constexpr` and attributes that change no meaning;
// with `sawLayout`, also [[no_unique_address]] (reported there).
inline bool attributesOnly(const Definition& d, bool& sawConstexpr, bool* sawLayout = nullptr) {
  if (d.params) return false;
  const std::vector<std::string>& t = d.body;
  std::size_t i = 0;
  while (i < t.size()) {
    const std::string& w = t[i];
    if (w == "inline" || w == "__inline" || w == "__inline__" || w == "__forceinline") {
      ++i;
      continue;
    }
    if (w == "constexpr") {
      sawConstexpr = true;
      ++i;
      continue;
    }
    if (w == "[" && i + 1 < t.size() && t[i + 1] == "[") {  // [[a, ns::b("x")]]
      i += 2;
      while (true) {
        if (i >= t.size()) return false;
        std::string ns, name = t[i++];
        if (i < t.size() && t[i] == "::") {
          if (i + 1 >= t.size()) return false;
          ns = name;
          name = t[i + 1];
          i += 2;
        }
        if (sawLayout != nullptr && detail::layoutAttribute(ns, name)) {
          *sawLayout = true;
        } else if (!detail::harmlessAttribute(ns, name) || !detail::stringArgs(t, i)) {
          return false;
        }
        if (i < t.size() && t[i] == ",") {
          ++i;
          continue;
        }
        break;
      }
      if (i + 1 >= t.size() || t[i] != "]" || t[i + 1] != "]") return false;
      i += 2;
      continue;
    }
    if (w == "__attribute__" || w == "__attribute") {  // __attribute__((a, b("x")))
      if (i + 2 >= t.size() || t[i + 1] != "(" || t[i + 2] != "(") return false;
      i += 3;
      while (true) {
        if (i >= t.size()) return false;
        if (!detail::harmlessAttribute("gnu", t[i++]) || !detail::stringArgs(t, i)) return false;
        if (i < t.size() && t[i] == ",") {
          ++i;
          continue;
        }
        break;
      }
      if (i + 1 >= t.size() || t[i] != ")" || t[i + 1] != ")") return false;
      i += 2;
      continue;
    }
    if (w == "__declspec") {  // __declspec(dllexport)
      if (i + 3 >= t.size() || t[i + 1] != "(") return false;
      std::string n = t[i + 2];
      if (n != "dllexport" && n != "dllimport" && n != "noinline" && n != "deprecated") return false;
      i += 3;
      if (!detail::stringArgs(t, i)) return false;
      if (i >= t.size() || t[i] != ")") return false;
      ++i;
      continue;
    }
    return false;
  }
  return true;
}

namespace detail {

// The tokens [b, e) are the parameter `p`, in parentheses or not, possibly
// converted to bool (`!!`, `(bool)`, `static_cast<bool>`). `toBool` tells
// whether a conversion was there. With `enclosed`, p itself must be in
// parentheses: the argument may be `a || b`, and `x` or `!!x` would then not
// be one operand (`L(a || b) && c` is `a || (b && c)` with `#define L(x) x`).
inline bool argument(const std::vector<std::string>& t, std::size_t b, std::size_t e, const std::string& p,
                     bool& toBool, bool enclosed) {
  bool inParens = false;
  while (true) {
    if (e - b == 1) return t[b] == p && (inParens || !enclosed);
    if (e - b >= 2 && t[b] == "(" && t[e - 1] == ")") {
      int depth = 0;
      bool outer = true;
      for (std::size_t k = b; k < e - 1; ++k) {
        depth += t[k] == "(" ? 1 : t[k] == ")" ? -1 : 0;
        if (depth == 0) outer = false;
      }
      if (outer) {
        ++b;
        --e;
        inParens = true;
        continue;
      }
      if (e - b >= 4 && t[b + 1] == "bool" && t[b + 2] == ")") {  // (bool) x
        toBool = true;
        b += 3;
        inParens = false;
        continue;
      }
      return false;
    }
    if (e - b >= 3 && t[b] == "!" && t[b + 1] == "!") {
      toBool = true;
      b += 2;
      inParens = false;
      continue;
    }
    if (e - b >= 4 && t[b] == "(" && t[b + 1] == "bool" && t[b + 2] == ")") {
      toBool = true;
      b += 3;
      inParens = false;
      continue;
    }
    if (e - b >= 7 && t[b] == "static_cast" && t[b + 1] == "<" && t[b + 2] == "bool" && t[b + 3] == ">" &&
        t[b + 4] == "(" && t[e - 1] == ")") {
      toBool = true;
      b += 5;
      --e;
      inParens = true;
      continue;
    }
    return false;
  }
}

inline bool constant(const std::string& c) {
  if (c == "true" || c == "false") return true;
  if (c.empty() || !std::isdigit(static_cast<unsigned char>(c[0]))) return false;
  for (char ch : c)
    if (!std::isalnum(static_cast<unsigned char>(ch))) return false;
  return true;
}

}  // namespace detail

// A hint about a condition: `(x)` (also converted to bool: `!!(x)`,
// `(bool)(x)`, `static_cast<bool>(x)`), or `__builtin_expect(E, c)` where E is
// x converted to bool and c a constant (there the call's parentheses enclose
// the argument, so `!!x` is enough).
// In a condition every such branch gives the same truth value.
inline bool hintForm(const Definition& d) {
  if (!d.params || d.params->size() != 1) return false;
  const std::string& p = d.params->front();
  const std::vector<std::string>& t = d.body;
  if (t.empty()) return false;
  bool toBool = false;
  if (detail::argument(t, 0, t.size(), p, toBool, true)) return true;
  if (t.size() >= 6 && t[0] == "__builtin_expect" && t[1] == "(" && t.back() == ")") {
    std::size_t comma = 0;
    int depth = 0;
    for (std::size_t k = 2; k + 1 < t.size(); ++k) {
      depth += t[k] == "(" ? 1 : t[k] == ")" ? -1 : 0;
      if (depth == 0 && t[k] == ",") {
        if (comma != 0) return false;
        comma = k;
      }
    }
    if (comma == 0 || comma + 2 != t.size() - 1 || !detail::constant(t[comma + 1])) return false;
    bool converted = false;
    return detail::argument(t, 2, comma, p, converted, false) && converted;
  }
  return false;
}

// Every definition of a macro, the branches not taken included (nullopt: one
// that could not be read).
inline Shape shapeOf(const std::vector<std::optional<Definition>>& defs) {
  Shape s;
  if (defs.empty()) return s;
  bool attrs = true, hints = true;
  for (const std::optional<Definition>& d : defs) {
    if (!d) return s;
    bool c = false, layout = false;
    attrs = attrs && attributesOnly(*d, c, &layout);
    s.constexprInSome = s.constexprInSome || c;
    s.layoutInSome = s.layoutInSome || layout;
    hints = hints && hintForm(*d);
  }
  s.form = attrs ? Form::attributes : hints ? Form::hint : Form::other;
  return s;
}

}  // namespace pork::macro_forms
