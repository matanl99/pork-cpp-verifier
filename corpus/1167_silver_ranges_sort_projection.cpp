// pork-args: --silver
// std-trust: builtin
//
// SLV-202: std::ranges::sort(r, comp, &P::k) sorts the elements by the
// field k; they move whole. Elements with equal keys may end in any order,
// so a claim on their order is a finding.
#include <algorithm>
#include <array>
#include <functional>
#include <vector>

struct P {
  int k;
  int w;
};

// rules: SLV-202
// expect: silver: assuming std::array::operator[], std::ranges::sort, type std::array
int array_by_key(std::array<P, 3> a) {
  std::ranges::sort(a, {}, &P::k);
  // analyzer: core.DivideZero: CSA does not model std::ranges::sort; Silver proves the divisor is 1
  return 10 / (a[0].k <= a[1].k && a[1].k <= a[2].k ? 1 : 0);
}

// rules: SLV-202
// expect: silver: assuming std::array::operator[], std::ranges::sort, type std::array
int array_by_key_descending(std::array<P, 3> a) {
  std::ranges::sort(a, std::ranges::greater{}, &P::k);
  // analyzer: core.DivideZero: CSA does not model std::ranges::sort; Silver proves the divisor is 1
  return 10 / (a[0].k >= a[2].k ? 1 : 0);
}

// rules: SLV-202
// expect: stone: not silver (error): division by zero
int strictly_increasing_bad(std::array<P, 2> a) {
  std::ranges::sort(a, {}, &P::k);
  return 10 / (a[0].k < a[1].k ? 1 : 0);
}

// The fields move with their element.
// rules: SLV-202
// expect: silver: assuming std::ranges::sort
int pairs_kept() {
  P a[2] = {{2, 20}, {1, 10}};
  std::ranges::sort(a, {}, &P::k);
  // analyzer: core.DivideZero: CSA does not model std::ranges::sort; Silver proves the divisor is 1
  return 10 / (a[0].w == 10 && a[1].w == 20 ? 1 : 0);
}

// Equal keys: either order.
// rules: SLV-202
// expect: stone: not silver (error): division by zero
int stable_bad() {
  P a[2] = {{1, 1}, {1, 2}};
  std::ranges::sort(a, {}, &P::k);
  return 10 / (a[0].w == 1 ? 1 : 0);
}

// rules: SLV-202
// expect: stone: not silver (error): division by zero
int reversed_bad() {
  P a[2] = {{1, 1}, {1, 2}};
  std::ranges::sort(a, {}, &P::k);
  return 10 / (a[0].w == 2 ? 1 : 0);
}

// rules: SLV-202
// expect: silver: assuming std::ranges::sort, std::vector size <= 16
int vector_by_key(std::vector<P> v) {
  if (v.size() > 4) return 0;
  std::ranges::sort(v, {}, &P::k);
  // analyzer: core.DivideZero: CSA does not model std::ranges::sort; Silver proves the divisor is 1
  return v.size() >= 2 ? 10 / (v[0].k <= v[1].k ? 1 : 0) : 0;
}
