// pork-args: --silver
//
// SLV-112: std::transform with one input sequence ([alg.transform]) and
// the <cctype> contracts for std::tolower and std::toupper (C 7.4/1: the
// argument is EOF or an unsigned char; the result depends on the locale, so
// it is only known to be in that range).

// std-trust: builtin
#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

// rules: SLV-112
// expect: silver: assuming
std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
  return s;
}

// rules: SLV-112
// expect: silver: assuming
std::string upper(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::toupper(c); });
  return s;
}

// A char may be negative: std::tolower's argument would be neither EOF nor
// an unsigned char.
// rules: SLV-112
// expect: stone: not silver: precondition of 'std::tolower': the argument is EOF or an unsigned char
std::string lower_signed(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](char c) { return std::tolower(c); });
  return s;
}

// Every element gets op's result, so out[0] is 1 or 2.
// rules: SLV-112
// expect: silver: assuming
int into_other(const std::vector<int>& v) {
  if (v.empty()) return 0;
  std::vector<int> out(v.size());
  std::transform(v.begin(), v.end(), out.begin(), [](int x) { return x > 0 ? 1 : 2; });
  return 10 / out[0];
}

// op runs on every element: x * 2 may overflow.
// rules: SLV-112
// expect: stone: not silver: arithmetic overflow
void doubled(std::vector<int>& v) {
  std::transform(v.begin(), v.end(), v.begin(), [](int x) { return x * 2; });
}

// rules: SLV-112
// expect: stone: not silver: precondition of 'std::transform': the destination holds [first, last)
void too_small(const std::vector<int>& v) {
  std::vector<int> out(1);
  std::transform(v.begin(), v.end(), out.begin(), [](int x) { return x / 2; });
}

// Shifted by one in the same vector: the order of the calls would matter.
// Stone's loan model already rejects it (Silver would check the overlap).
// rules: SLV-112, STN-62
// expect: not-stone: loans: iterator arguments 1 and 3 of 'std::transform' may point into the same object
void shifted(std::vector<int>& v) {
  if (v.size() < 2) return;
  std::transform(v.begin() + 1, v.end(), v.begin(), [](int x) { return x / 2; });
}

// rules: SLV-112
// expect: stone: not silver: cannot translate to C: std::transform with a lambda that captures by reference
void captured(std::vector<int>& v, const int& step) {
  std::transform(v.begin(), v.end(), v.begin(), [&](int x) { return x / step; });
}
