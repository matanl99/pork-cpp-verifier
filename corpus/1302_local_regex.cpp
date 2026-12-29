// std-trust: builtin
#include <regex>

// rules: STN-171
// expect: stone: assuming input std::locale, throws std::regex_error
unsigned groups() {
  std::regex pattern("a(b)(cd)");
  return pattern.mark_count();
}

// rules: STN-171
// expect: stone: assuming input std::locale, throws std::regex_error
unsigned fixed() {
  const std::regex pattern{"(p)2"};
  return (pattern).mark_count();
}

// rules: STN-171
// expect: stone: assuming input std::locale
unsigned blank() {
  std::regex pattern;
  return pattern.mark_count();
}

// rules: STN-171
// expect: not-stone
unsigned malformed() {
  std::regex pattern("a(");
  return pattern.mark_count();
}

// rules: STN-171
// expect: not-stone
unsigned invalid_class() {
  std::regex pattern{"["};
  return pattern.mark_count();
}

// rules: STN-171
// expect: not-stone
unsigned explicit_length(unsigned length) {
  std::regex pattern("abc", length);
  return pattern.mark_count();
}

// rules: STN-171
// expect: not-stone
unsigned other_syntax() {
  std::regex pattern("(a)", std::regex::basic);
  return pattern.mark_count();
}

struct Custom : std::regex_traits<char> {};

// rules: STN-171
// expect: not-stone
unsigned customized() {
  std::basic_regex<char, Custom> pattern("(y)");
  return pattern.mark_count();
}

// rules: STN-171
// expect: not-stone
unsigned reassigned() {
  std::regex pattern("z");
  pattern.assign("(");
  return pattern.mark_count();
}

// rules: STN-171
// expect: not-stone
std::regex escape() {
  std::regex pattern("z");
  return pattern;
}

// rules: STN-171
// expect: not-stone
unsigned alias() {
  const std::regex pattern("abc");
  const auto& ref = pattern;
  return ref.mark_count();
}

// rules: STN-171
// expect: not-stone
bool search() {
  std::regex pattern("z");
  return std::regex_search("xyz", pattern);
}

// Even a zero-terminated prefix must not hide an unchecked suffix.
// rules: STN-171
// expect: not-stone
unsigned embedded_zero() {
  std::regex pattern("a\0[");
  return pattern.mark_count();
}

// rules: STN-171
// expect: not-stone
unsigned throwing_path(bool bad) {
  std::regex pattern(bad ? "(" : "(ok)");
  return pattern.mark_count();
}
