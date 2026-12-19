// pork-args: --silver
// std-trust: builtin
//
// SLV-169: std::to_string of an integer is its decimal text.

#include <climits>
#include <pork/annotations.hpp>
#include <string>

// rules: SLV-169
// expect: silver
int expect_size(unsigned long n, unsigned long wanted) {
  PORK_PRE(n == wanted);
  return 0;
}

// rules: SLV-169
// expect: silver: assuming
int negative_text() {
  std::string s = std::to_string(-123);
  return expect_size(s.size(), 4) + expect_size(s[0] == '-' ? 1 : 0, 1) + expect_size(s[3] == '3' ? 1 : 0, 1);
}

// rules: SLV-169
// expect: silver: assuming
int zero_text() {
  std::string s = std::to_string(0);
  return expect_size(s.size(), 1) + expect_size(s[0] == '0' ? 1 : 0, 1);
}

// rules: SLV-169
// expect: silver: assuming
int smallest_int() {
  std::string s = std::to_string(INT_MIN);
  return expect_size(s.size(), 11);
}

// rules: SLV-169
// expect: stone: not silver: precondition of 'expect_size'
int wrong_length() {
  std::string s = std::to_string(42);
  return expect_size(s.size(), 3);
}

// rules: SLV-169
// expect: silver: assuming
int any_int(int x) {
  std::string s = std::to_string(x);
  return expect_size(s.size() >= 1 && s.size() <= 11 ? 1 : 0, 1);
}
