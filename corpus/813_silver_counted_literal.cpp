// pork-args: --silver --vector-bound 4
// std-trust: builtin
//
// std::string_view(lit, n) and std::string(lit, n) take the first n
// characters of the literal's array, an embedded '\0' included (SLV-45);
// without a count the literal stops at the first '\0'.

#include <cassert>
#include <string>
#include <string_view>

// rules: SLV-45
// expect: silver: assuming
int string_with_embedded_nul() {
  std::string s("a\0b", 3);
  assert(s.size() == 3 && s[1] == '\0' && s[2] == 'b');
  return 1;
}

// rules: SLV-45
// expect: stone: not silver (error): assertion
int string_with_embedded_nul_wrong() {
  std::string s("a\0b", 3);
  assert(s.size() != 3);
  return 1;
}

// rules: SLV-45
// expect: silver: assuming
int view_with_embedded_nul() {
  std::string_view v("a\0b", 3);
  assert(v.size() == 3 && v[1] == '\0' && v[2] == 'b');
  return 1;
}

// rules: SLV-45
// expect: stone: not silver (error): assertion
int view_with_embedded_nul_wrong() {
  std::string_view v("a\0b", 3);
  assert(v[2] != 'b');
  return 1;
}

// Without a count: up to the first '\0'.
// rules: SLV-45
// expect: silver: assuming
int view_without_count() {
  std::string_view v = "a\0b";
  assert(v.size() == 1);
  return 1;
}

// rules: SLV-45
// expect: silver: assuming
int counts_of_zero() {
  std::string_view v("abc", 0);
  std::string s("abc", 0);
  assert(v.empty() && s.empty());
  return 1;
}

// The closing '\0' is in the literal's array.
// rules: SLV-45
// expect: silver: assuming
int view_with_closing_nul() {
  std::string_view v("ab", 3);
  assert(v.size() == 3 && v[2] == '\0');
  return 1;
}

// rules: SLV-45
// expect: stone: not silver (error): precondition of 'std::string_view::basic_string_view': [s, s + count) is a valid range
int view_past_literal() {
  std::string_view v("ab", 4);
  return static_cast<int>(v.size());
}

// rules: SLV-45
// expect: stone: not silver (error): precondition of 'std::string': [s, s + count) is a valid range
int string_past_literal() {
  std::string s("ab", 4);
  return static_cast<int>(s.size());
}

// The view points at the literal, which has static storage.
// rules: SLV-45
// expect: silver: assuming
std::string_view view_returned() { return std::string_view("ab", 2); }

// A view into a string's characters borrows them; a string copies them.
// rules: SLV-45, STN-62
// expect: not-stone: loans: changes 's' while 'v' borrows 's[*]'
int view_of_data_after_growth() {
  std::string s = "abc";
  std::string_view v(s.data(), 2);
  s += "de";
  return v[0];
}

// rules: SLV-45
// expect: stone: assuming
int string_of_data_after_growth() {
  std::string t = "abc";
  std::string s(t.data(), 2);
  t += "de";
  return s[0];
}
