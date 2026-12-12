// pork-args: --silver --silver-timeout=30
//
// Antal-konstruktorer och std::string::replace i Silver (SLV-47). Värdena
// kontrolleras med assert; samma assert håller med libstdc++.

#include <cassert>
#include <string>
#include <vector>

#include <pork/annotations.hpp>

// rules: SLV-47
// expect: silver: assuming
void replace_middle() {
  std::string s = "abcdef";
  s.replace(1, 2, "XYZ");
  assert(s == "aXYZdef");
}

// count längre än resten: bara till slutet.
// rules: SLV-47
// expect: silver: assuming
void replace_tail() {
  std::string s = "abcdef";
  s.replace(4, 100, "Q");
  assert(s == "abcdQ");
}

// rules: SLV-47
// expect: silver: assuming
void replace_at_end() {
  std::string s = "abcdef";
  s.replace(6, 0, "zz");
  assert(s == "abcdefzz");
}

// rules: SLV-47
// expect: silver: assuming
void replace_shrink() {
  std::string s = "abcdef";
  s.replace(0, 5, "");
  assert(s == "f");
}

// rules: SLV-47
// expect: stone: not silver: std::string::replace throws std::out_of_range: pos > size()
void replace_past_end() {
  std::string s = "abc";
  s.replace(4, 1, "x");
}

// rules: SLV-47
// expect: stone: not silver: std::string may grow beyond 24 elements
void replace_grows(std::string& s, const std::string& x) {
  PORK_PRE(s.size() <= 16);
  s.replace(0, 0, x);
}

// Godtyckliga argument: längden och tecknen runt det bytta.
// rules: SLV-47
// expect: silver: assuming
void replace_general(std::string s, unsigned long p, unsigned long n, const std::string& x) {
  PORK_PRE(p <= s.size() && s.size() + x.size() <= 16);
  unsigned long before = s.size();
  unsigned long r = n < before - p ? n : before - p;
  std::string orig = s;
  s.replace(p, n, x);
  assert(s.size() == before - r + x.size());
  assert(p == 0 || s[0] == orig[0]);
  assert(x.size() == 0 || s[p] == x[0]);
  assert(p + r >= before || s[p + x.size()] == orig[p + r]);
}

// rules: SLV-47
// expect: silver: assuming
void string_fill() {
  std::string s(3, '-');
  assert(s == "---");
  std::string e = "+" + std::string(2, ' ') + "+";
  assert(e == "+  +");
}

// rules: SLV-47
// expect: silver: assuming
void string_fill_n(unsigned long n) {
  PORK_PRE(n <= 16);
  std::string s(n, 'a');
  assert(s.size() == n);
  assert(n == 0 || s[n - 1] == 'a');
}

// rules: SLV-47
// expect: stone: not silver: std::string may grow beyond 24 elements
std::string string_fill_unbounded(unsigned long n) { return std::string(n, '-'); }

// rules: SLV-47
// expect: silver: assuming
void vector_fill() {
  std::vector<int> v(3, 7);
  assert(v.size() == 3 && v[2] == 7);
  std::vector<int> z(2);
  assert(z.size() == 2 && z[1] == 0);
}

// rules: SLV-47
// expect: stone: not silver: std::vector may grow beyond 24 elements
std::vector<int> vector_fill_unbounded(unsigned long n) { return std::vector<int>(n, 1); }
