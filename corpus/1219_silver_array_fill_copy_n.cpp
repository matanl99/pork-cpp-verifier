// pork-args: --silver --no-warnings
// std-trust: builtin
// SLV-217: std::fill_n and std::copy_n over places in an array of fixed
// size, with a run-time count or offset, checked to stay in the array.
#include <algorithm>
#include <array>
#include <cassert>

// rules: SLV-217
// expect: silver: assuming
int fill_prefix(int n) {
  std::array<int, 4> a{};
  if (n < 1 || n > 3) return 0;
  std::fill_n(a.begin(), n, 7);
  assert(a[3] == 0 && a[n - 1] == 7);
  return a[0];
}

// rules: SLV-217
// expect: fill_too_far: stone: not silver (error): precondition of 'std::fill_n': [first, first + n) is a valid range
int fill_too_far(int n) {
  std::array<int, 4> a{};
  if (n < 0 || n > 5) return 0;
  std::fill_n(a.begin(), n, 7);
  return a[0];
}

// rules: SLV-217
// expect: fill_from_offset: stone: not silver (error): precondition of 'std::fill_n': [first, first + n) is a valid range
int fill_from_offset(int k) {
  std::array<int, 4> a{};
  if (k < 0 || k > 4) return 0;
  std::fill_n(a.begin() + k, 2, 7);
  return a[0];
}

// rules: SLV-217
// expect: silver: assuming
int fill_negative_count(int n) {
  std::array<int, 4> a{};
  if (n > 4) return 0;
  std::fill_n(a.begin(), n, 7);
  return a[3];
}

// rules: SLV-217
// expect: silver: assuming
int fill_builtin(int n) {
  int a[4] = {};
  if (n < 0 || n > 4) return 0;
  std::fill_n(std::begin(a), n, 7);
  return a[0];
}

// rules: SLV-217
// expect: silver: assuming
int copy_tail(int n) {
  std::array<int, 4> src{1, 2, 3, 4};
  std::array<int, 4> dst{};
  if (n < 2 || n > 4) return 0;
  std::copy_n(src.begin() + 1, n - 1, dst.begin());
  assert(dst[0] == 2 && dst[3] == 0);
  return dst[0];
}

// rules: SLV-217
// expect: copy_too_small: stone: not silver (error): precondition of 'std::copy_n': the destination holds n elements
int copy_too_small(int n) {
  std::array<int, 4> src{1, 2, 3, 4};
  std::array<int, 2> dst{};
  if (n < 0 || n > 4) return 0;
  std::copy_n(src.begin(), n, dst.begin());
  return dst[0];
}
