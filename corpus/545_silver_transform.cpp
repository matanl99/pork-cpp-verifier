// pork-args: --silver
//
// SLV-112: std::transform with one input sequence ([alg.transform]) and
// the <cctype> contracts for std::tolower and std::toupper (C 7.4/1: the
// argument is EOF or an unsigned char; the result depends on the locale, so
// it is only known to be in that range).

// std-trust: builtin
#include <algorithm>
#include <array>
#include <cassert>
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

// Over a std::array: its iterators are positions (STN-191), as for
// std::for_each, std::fill and std::sort. The result is not used.
// rules: SLV-112
// expect: silver: std::transform
int halve_array(std::array<int, 4> v) {
  std::transform(v.begin(), v.end(), v.begin(), [](int x) { return x / 2; });
  assert(v[0] <= 1073741823);
  return v[0];
}

// A bound one too tight: v[0] = INT_MAX gives 1073741823.
// rules: SLV-112
// expect: stone: not silver: assertion 'v[0] <= 1073741822'
int halve_array_wrong(std::array<int, 4> v) {
  std::transform(v.begin(), v.end(), v.begin(), [](int x) { return x / 2; });
  assert(v[0] <= 1073741822);
  return v[0];
}

// Into another std::array, of another element type.
// rules: SLV-112
// expect: silver: std::transform
long low_bits(const std::array<int, 4>& in) {
  std::array<long, 4> out{};
  std::transform(in.begin(), in.end(), out.begin(), [](int x) { return x & 7; });
  assert(out[3] >= 0 && out[3] < 8);
  return out[3];
}

// rules: SLV-112
// expect: stone: not silver: precondition of 'std::transform': the destination holds [first, last)
int into_short_array() {
  std::array<int, 4> in{1, 2, 3, 4};
  std::array<int, 2> out{};
  std::transform(in.begin(), in.end(), out.begin(), [](int x) { return x; });
  return out[0];
}

struct Levels {
  std::array<short, 8> cells{};
  // rules: SLV-112
  // expect: silver: std::transform
  void halve() { std::transform(cells.begin(), cells.end(), cells.begin(), [](short c) { return c / 2; }); }
};

// rules: SLV-112
// expect: silver: std::transform
int levels() {
  Levels g;
  g.cells[7] = 9;
  g.halve();
  assert(g.cells[7] == 4 && g.cells[0] == 0);
  return g.cells[7];
}

// rules: SLV-112
// expect: stone: not silver: cannot translate to C: std::transform over an array whose result is used (not translated yet)
int array_end(std::array<int, 4> v) {
  auto e = std::transform(v.begin(), v.end(), v.begin(), [](int x) { return x & 3; });
  return e == v.end() ? 1 : 0;
}

