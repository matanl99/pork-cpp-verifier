// pork-args: --silver --vector-bound 4
// std-trust: builtin
//
// A std::span of char made from a std::string that is a path covers its
// size() characters, not the '\0' after them (SLV-96, SLV-129), and Stone
// keeps the string alive and unchanged in size while the span is used.

#include <cassert>
#include <span>
#include <string>

// rules: SLV-96
// expect: silver: assuming
int span_of_string() {
  std::string s = "abc";
  std::span<const char> w(s);
  assert(w.size() == 3 && w[2] == 'c');
  return 1;
}

// rules: SLV-96
// expect: stone: not silver (error): assertion
int span_of_string_wrong() {
  std::string s = "abc";
  std::span<const char> w(s);
  assert(w.size() != 3);
  return 1;
}

// The '\0' after the characters is not in the span.
// rules: SLV-96
// expect: stone: not silver (error): precondition of 'std::span::operator[]': index < size()
int span_past_characters() {
  std::string s = "abc";
  std::span<const char> w(s);
  return w[3];
}

// rules: SLV-96
// expect: silver: assuming
int span_of_empty_string() {
  std::string s;
  std::span<const char> w = s;
  assert(w.empty());
  return 1;
}

// A character changed in place shows in the span.
// rules: SLV-96
// expect: silver: assuming
int span_sees_change() {
  std::string s = "abc";
  std::span<const char> w(s);
  s[1] = 'x';
  assert(w[1] == 'x');
  return 1;
}

// rules: SLV-129
// expect: silver: assuming
int span_writes_string() {
  std::string s = "abc";
  std::span<char> w(s);
  w[0] = 'z';
  assert(s == "zbc");
  return 1;
}

// rules: SLV-96
// expect: silver: assuming
int span_of_parameter(const std::string& s) {
  std::span<const char> w(s);
  return w.empty() ? 0 : w[0];
}

// rules: SLV-96, STN-62
// expect: not-stone: loans: changes 's' while 'w' borrows 's[*]'
int span_after_growth() {
  std::string s = "abc";
  std::span<const char> w(s);
  s += "de";
  return w[0];
}

// rules: SLV-96, STN-10
// expect: not-stone: loans: returns a loan of 's[*]', which does not outlive the function
std::span<const char> span_outlives_string() {
  std::string s = "abc";
  return std::span<const char>(s);
}
