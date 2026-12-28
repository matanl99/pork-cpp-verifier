// pork-args: --silver --no-warnings
// std-trust: builtin
// SLV-222: replace_copy, remove_copy and rotate_copy (and the _if forms)
// between arrays of fixed size, with a run-time destination.
#include <algorithm>
#include <array>
#include <cassert>

// rules: SLV-222
// expect: replaced_too_late: stone: not silver (error): precondition of 'std::replace_copy': the destination holds [first, last)
int replaced_too_late(int k) {
  std::array<int, 3> src{1, 2, 1};
  std::array<int, 5> dst{};
  if (k < 0 || k > 3) return 0;
  std::replace_copy(src.begin(), src.end(), dst.begin() + k, 1, 9);
  return dst[0];
}

// rules: SLV-222
// expect: silver: assuming
int replaced_in_room(int k) {
  std::array<int, 3> src{1, 2, 1};
  std::array<int, 5> dst{};
  if (k < 0 || k > 2) return 0;
  std::replace_copy(src.begin(), src.end(), dst.begin() + k, 1, 9);
  assert(dst[k] == 9 && dst[k + 1] == 2 && dst[k + 2] == 9);
  return dst[0];
}

// rules: SLV-222
// expect: silver: assuming
int replaced_by_test(int k) {
  std::array<int, 3> src{1, 2, 1};
  std::array<int, 5> dst{};
  if (k < 0 || k > 2) return 0;
  std::replace_copy_if(src.begin(), src.end(), dst.begin() + k, [](int x) { return x > 1; }, 0);
  assert(dst[k] == 1 && dst[k + 1] == 0);
  return dst[0];
}

// rules: SLV-222
// expect: silver: assuming
int kept_one(int k) {
  std::array<int, 3> src{1, 2, 1};
  std::array<int, 5> dst{};
  if (k < 0 || k > 4) return 0;
  std::remove_copy(src.begin(), src.end(), dst.begin() + k, 1);
  assert(dst[k] == 2);
  return dst[0];
}

// rules: SLV-222
// expect: kept_two_at_end: stone: not silver (error): precondition of 'std::remove_copy': the destination has room
int kept_two_at_end(int k) {
  std::array<int, 3> src{1, 2, 3};
  std::array<int, 5> dst{};
  if (k < 0 || k > 4) return 0;
  std::remove_copy(src.begin(), src.end(), dst.begin() + k, 1);
  return dst[0];
}

// rules: SLV-222
// expect: silver: assuming
int kept_by_test(int k) {
  std::array<int, 3> src{1, 2, 1};
  std::array<int, 5> dst{};
  if (k < 0 || k > 4) return 0;
  std::remove_copy_if(src.begin(), src.end(), dst.begin() + k, [](int x) { return x == 1; });
  assert(dst[k] == 2);
  return dst[0];
}

// rules: SLV-222
// expect: rotated_too_late: stone: not silver (error): precondition of 'std::rotate_copy': the destination holds [first, last)
int rotated_too_late(int k) {
  std::array<int, 3> src{1, 2, 3};
  std::array<int, 5> dst{};
  if (k < 0 || k > 3) return 0;
  std::rotate_copy(src.begin(), src.begin() + 1, src.end(), dst.begin() + k);
  return dst[0];
}

// rules: SLV-222
// expect: silver: assuming
int rotated_at(int k, int m) {
  std::array<int, 3> src{1, 2, 3};
  std::array<int, 5> dst{};
  if (k < 0 || k > 2 || m < 0 || m > 3) return 0;
  auto middle = src.begin();
  middle += m;
  std::rotate_copy(src.begin(), middle, src.end(), dst.begin() + k);
  assert(dst[k] == src[m % 3]);
  return dst[0];
}

// The value arguments are evaluated at the call, also for an empty range.
// rules: SLV-222
// expect: old_value_overflows: stone: not silver (error): arithmetic overflow
int old_value_overflows(int n) {
  std::array<int, 3> src{1, 2, 3};
  std::array<int, 3> dst{};
  std::replace_copy(src.begin(), src.begin(), dst.begin(), n + 1, 7);
  return dst[0];
}

// rules: SLV-222
// expect: removed_value_overflows: stone: not silver (error): arithmetic overflow
int removed_value_overflows(int n) {
  std::array<int, 3> src{1, 2, 3};
  std::array<int, 3> dst{};
  std::remove_copy(src.begin(), src.begin(), dst.begin(), n + 1);
  return dst[0];
}

// fill_n converts its value only when it writes (SLV-217).
// rules: SLV-217
// expect: silver: assuming
int nothing_to_fill(int n) {
  std::array<int, 3> dst{};
  if (n > 0) return 0;
  std::fill_n(dst.begin(), n, 1e20);
  return dst[0];
}
