// pork-args: --silver --no-warnings
// std-trust: builtin
// SLV-219: std::equal, std::swap_ranges and std::iter_swap over arrays of
// fixed size, with run-time offsets checked to stay in the arrays.
#include <algorithm>
#include <array>
#include <cassert>

// rules: SLV-219
// expect: equal_short: stone: not silver (error): precondition of 'std::equal': first2 holds [first1, last1)
bool equal_short(int k) {
  std::array<int, 4> x{1, 2, 3, 4};
  std::array<int, 4> y{1, 2, 3, 4};
  if (k < 0 || k > 2) return false;
  return std::equal(x.begin(), x.end(), y.begin() + k);
}

// rules: SLV-219
// expect: silver: assuming
bool equal_at_one(int k) {
  std::array<int, 4> x{1, 2, 3, 4};
  std::array<int, 6> y{0, 1, 2, 3, 4, 0};
  if (k < 0 || k > 2) return false;
  bool same = std::equal(x.begin(), x.end(), y.begin() + k);
  assert(same == (k == 1));
  return same;
}

// rules: SLV-219
// expect: silver: assuming
bool equal_lengths(int k) {
  std::array<int, 4> x{1, 2, 3, 4};
  std::array<int, 4> y{1, 2, 3, 4};
  if (k < 0 || k > 4) return false;
  bool same = std::equal(x.begin() + k, x.end(), y.begin(), y.end());
  assert(same == (k == 0));
  return same;
}

// rules: SLV-219
// expect: swap_short: stone: not silver (error): precondition of 'std::swap_ranges': first2 holds [first1, last1)
int swap_short(int k) {
  std::array<int, 4> x{1, 2, 3, 4};
  std::array<int, 4> y{};
  if (k < 0 || k > 2) return 0;
  std::swap_ranges(x.begin(), x.end(), y.begin() + k);
  return y[0];
}

// rules: SLV-219
// expect: silver: assuming
int swap_into_room(int k) {
  std::array<int, 2> x{1, 2};
  std::array<int, 4> y{5, 6, 7, 8};
  if (k < 0 || k > 2) return 0;
  std::swap_ranges(x.begin(), x.end(), y.begin() + k);
  assert(y[k] == 1 && x[0] == 5 + k);
  return y[0];
}

// rules: SLV-219
// expect: silver: assuming
int swap_one(int k) {
  std::array<int, 4> x{1, 2, 3, 4};
  std::array<int, 4> y{9, 9, 9, 9};
  if (k < 0 || k > 3) return 0;
  auto it = x.begin();
  it += k;
  std::iter_swap(it, y.begin());
  assert(x[k] == 9 && y[0] == k + 1);
  return x[0];
}

// rules: SLV-219
// expect: swap_end: stone: not silver (error): precondition of 'std::iter_swap': both iterators name an element
int swap_end(int k) {
  std::array<int, 4> x{1, 2, 3, 4};
  std::array<int, 4> y{9, 9, 9, 9};
  if (k < 0 || k > 4) return 0;
  auto it = x.begin();
  it += k;
  std::iter_swap(it, y.begin());
  return x[0];
}
