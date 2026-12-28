// pork-args: --silver --no-warnings
// std-trust: builtin
// SLV-223: move, copy_if, replace, remove, unique and rotate over arrays of
// fixed size, with run-time positions.
#include <algorithm>
#include <array>
#include <cassert>

// rules: SLV-223
// expect: moved_too_late: stone: not silver (error): precondition of 'std::move': the destination holds [first, last)
int moved_too_late(int k) {
  std::array<int, 3> src{1, 2, 3};
  std::array<int, 5> dst{};
  if (k < 0 || k > 3) return 0;
  std::move(src.begin(), src.end(), dst.begin() + k);
  return dst[0];
}

// rules: SLV-223
// expect: odd_ones_too_late: stone: not silver (error): precondition of 'std::copy_if': the destination has room
int odd_ones_too_late(int k) {
  std::array<int, 5> src{1, 2, 3, 4, 5};
  std::array<int, 4> dst{};
  if (k < 0 || k > 4) return 0;
  std::copy_if(src.begin(), src.end(), dst.begin() + k, [](int x) { return x % 2 == 1; });
  return dst[0];
}

// rules: SLV-223
// expect: silver: assuming
int odd_ones(int k) {
  std::array<int, 5> src{1, 2, 3, 4, 5};
  std::array<int, 4> dst{};
  if (k < 0 || k > 1) return 0;
  std::copy_if(src.begin(), src.end(), dst.begin() + k, [](int x) { return x % 2 == 1; });
  assert(dst[k + 2] == 5);
  return dst[0];
}

// rules: SLV-223
// expect: silver: assuming
int replaced_in_prefix(int k) {
  std::array<int, 5> vals{1, 2, 2, 3, 2};
  if (k < 0 || k > 5) return 0;
  auto end = vals.begin();
  end += k;
  std::replace(vals.begin(), end, 2, 7);
  assert((k == 5 || vals[4] == 2) && (k < 2 || vals[1] == 7));
  return vals[0];
}

// rules: SLV-223
// expect: replaced_value_overflows: stone: not silver (error): arithmetic overflow
int replaced_value_overflows(int n) {
  std::array<int, 3> vals{1, 2, 3};
  std::replace(vals.begin(), vals.begin(), n + 1, 0);
  return vals[0];
}

// rules: SLV-223
// expect: silver: assuming
int twos_removed() {
  std::array<int, 5> vals{1, 2, 2, 3, 2};
  std::remove(vals.begin(), vals.end(), 2);
  assert(vals[0] == 1 && vals[1] == 3);
  return vals[0];
}

// The places after the kept elements are unspecified.
// rules: SLV-223
// expect: tail_after_remove: stone: not silver (error): assertion
int tail_after_remove() {
  std::array<int, 5> vals{1, 2, 2, 3, 2};
  std::remove_if(vals.begin(), vals.end(), [](int x) { return x == 2; });
  assert(vals[2] == 2);
  return vals[0];
}

// rules: SLV-223
// expect: silver: assuming
int runs_folded(int k) {
  std::array<int, 5> vals{1, 1, 2, 2, 3};
  if (k < 0 || k > 5) return 0;
  auto end = vals.begin();
  end += k;
  std::unique(vals.begin(), end);
  assert(k < 4 || vals[1] == 2);
  return vals[0];
}

// rules: SLV-223
// expect: silver: assuming
int rotated_at(int m) {
  std::array<int, 5> vals{1, 2, 3, 4, 5};
  if (m < 0 || m > 5) return 0;
  auto middle = vals.begin();
  middle += m;
  std::rotate(vals.begin(), middle, vals.end());
  assert(vals[0] == (m == 5 ? 1 : m + 1) && vals[4] == (m == 0 ? 5 : m));
  return vals[0];
}
