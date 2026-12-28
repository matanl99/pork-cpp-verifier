// pork-args: --silver
// std-trust: builtin
//
// SLV-95, SLV-167, SLV-202: std::sort and std::ranges::sort are not
// stable ([sort]), so with a projection, or over floating-point elements,
// no order among equivalent elements is proved. std::stable_sort and
// std::ranges::stable_sort are stable ([stable.sort]) in the same forms:
// by a field, over a C array, and over floating-point elements, equivalent
// elements keep their relative order.
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <functional>

struct P {
  int k;
  int w;
};

// rules: SLV-202
// expect: silver: assuming
int stable_by_key_keeps_order() {
  P a[3] = {{2, 0}, {1, 1}, {1, 2}};
  std::ranges::stable_sort(a, {}, &P::k);
  // analyzer: core.DivideZero: CSA does not model std::ranges::stable_sort; Silver proves the divisor is 1
  return 10 / (a[0].w == 1 && a[1].w == 2 && a[2].w == 0 ? 1 : 0);
}

// rules: SLV-202
// expect: silver: assuming
int stable_by_key_descending_keeps_order() {
  std::array<P, 3> a = {{{1, 1}, {2, 0}, {1, 2}}};
  std::ranges::stable_sort(a, std::ranges::greater{}, &P::k);
  // analyzer: core.DivideZero: CSA does not model std::ranges::stable_sort; Silver proves the divisor is 1
  return 10 / (a[0].w == 0 && a[1].w == 1 && a[2].w == 2 ? 1 : 0);
}

// rules: SLV-202
// expect: stone: not silver (error): division by zero
int unstable_by_key_claims_order() {
  P a[3] = {{2, 0}, {1, 1}, {1, 2}};
  std::ranges::sort(a, {}, &P::k);
  return 10 / (a[0].w == 1 && a[1].w == 2 ? 1 : 0);
}

// rules: SLV-95
// expect: silver: assuming
bool stable_keeps_negative_zero(void) {
  std::array<double, 4> a{};
  a[1] = -0.0;
  std::stable_sort(a.begin(), a.end());
  assert(std::signbit(a[1]) && !std::signbit(a[0]));
  return true;
}

// rules: SLV-95
// expect: silver: assuming
bool ranges_stable_over_c_array(void) {
  double a[3] = {0.0, -0.0, -1.0};
  std::ranges::stable_sort(a);
  assert(a[0] == -1.0 && !std::signbit(a[1]) && std::signbit(a[2]));
  return true;
}

// rules: SLV-95
// expect: stone: not silver (error): assertion
bool ranges_unstable_over_c_array(void) {
  double a[3] = {0.0, -0.0, -1.0};
  std::ranges::sort(a);
  assert(!std::signbit(a[1]));
  return true;
}
