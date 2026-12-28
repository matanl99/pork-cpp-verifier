// pork-args: --silver --no-warnings
// std-trust: builtin
// SLV-220: std::copy_backward and std::reverse_copy between arrays of
// fixed size, with a run-time destination checked to hold the range.
#include <algorithm>
#include <array>
#include <cassert>

// rules: SLV-220
// expect: backward_too_early: stone: not silver (error): precondition of 'std::copy_backward': [d_last - (last - first), d_last) is a valid range
int backward_too_early(int k) {
  std::array<int, 3> src{1, 2, 3};
  std::array<int, 5> dst{};
  if (k < 0 || k > 5) return 0;
  std::copy_backward(src.begin(), src.end(), dst.begin() + k);
  return dst[0];
}

// rules: SLV-220
// expect: silver: assuming
int backward_in_room(int k) {
  std::array<int, 3> src{1, 2, 3};
  std::array<int, 5> dst{};
  if (k < 3 || k > 5) return 0;
  std::copy_backward(src.begin(), src.end(), dst.begin() + k);
  assert(dst[k - 1] == 3 && dst[k - 3] == 1);
  return dst[0];
}

// rules: SLV-220
// expect: reversed_too_late: stone: not silver (error): precondition of 'std::reverse_copy': the destination holds [first, last)
int reversed_too_late(int k) {
  std::array<int, 3> src{1, 2, 3};
  std::array<int, 5> dst{};
  if (k < 0 || k > 3) return 0;
  std::reverse_copy(src.begin(), src.end(), dst.begin() + k);
  return dst[0];
}

// rules: SLV-220
// expect: silver: assuming
int reversed_in_room(int k) {
  std::array<int, 3> src{1, 2, 3};
  std::array<int, 5> dst{};
  if (k < 0 || k > 2) return 0;
  std::reverse_copy(src.begin(), src.end(), dst.begin() + k);
  assert(dst[k] == 3 && dst[k + 2] == 1);
  return dst[0];
}

// rules: SLV-220
// expect: silver: assuming
int reversed_tail(int k) {
  std::array<int, 4> src{1, 2, 3, 4};
  std::array<int, 4> dst{};
  if (k < 0 || k > 4) return 0;
  auto from = src.begin();
  from += k;
  std::reverse_copy(from, src.end(), dst.begin());
  assert(k == 4 || dst[0] == 4);
  return dst[0];
}
