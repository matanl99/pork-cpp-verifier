// pork-args: --silver
//
// SLV-95, SLV-167: std::sort is not stable ([sort]). For floating-point
// elements, -0.0 and 0.0 are equivalent under < and still tell apart
// (std::signbit), so the model lets equivalent elements come out in any
// order: neither place of the negative zero is proved. The values are
// sorted all the same, and integers, whose equivalent elements are equal,
// keep the exact model.

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <functional>

// rules: SLV-95
// expect: stone: not silver (error): assertion 'std::signbit(a[1])'
bool zero_kept(void) {
  std::array<double, 4> a{};
  a[1] = -0.0;
  std::sort(a.begin(), a.end());
  assert(std::signbit(a[1]));
  return true;
}

// rules: SLV-95
// expect: stone: not silver (error): assertion '!std::signbit(a[1])'
bool zero_moved(void) {
  std::array<double, 4> a{};
  a[1] = -0.0;
  std::sort(a.begin(), a.end());
  assert(!std::signbit(a[1]));
  return true;
}

// rules: SLV-167
// expect: stone: not silver (error): assertion 'std::signbit(a[1])'
bool zero_kept_greater(void) {
  std::array<double, 3> a{};
  a[1] = -0.0;
  std::sort(a.begin(), a.end(), std::greater<>{});
  assert(std::signbit(a[1]));
  return true;
}

// rules: SLV-95
// expect: silver: assuming
bool values_sorted(double x) {
  std::array<double, 4> a = {3.0, -0.0, x, 0.0};
  std::sort(a.begin(), a.end());
  assert(a[0] <= a[1] && a[1] <= a[2] && a[2] <= a[3]);
  return true;
}

// rules: SLV-95
// expect: silver: assuming
bool integers_exact(void) {
  std::array<int, 4> a = {3, 1, 2, 0};
  std::sort(a.begin(), a.end());
  assert(a[0] == 0 && a[1] == 1 && a[2] == 2 && a[3] == 3);
  return true;
}
