// pork-args: --silver --no-warnings
// std-trust: builtin
// SLV-218: std::copy between arrays of fixed size, with a run-time
// offset, checked to fit in the destination.
#include <algorithm>
#include <array>
#include <cassert>
#include <iterator>

// rules: SLV-218
// expect: shifted_too_far: stone: not silver (error): precondition of 'std::copy': the destination holds [first, last)
int shifted_too_far(int k) {
  std::array<int, 4> src{1, 2, 3, 4};
  std::array<int, 4> dst{};
  if (k < 0 || k > 2) return 0;
  std::copy(src.begin(), src.end(), dst.begin() + k);
  return dst[0];
}

// rules: SLV-218
// expect: silver: assuming
int shifted_in_room(int k) {
  std::array<int, 4> src{1, 2, 3, 4};
  std::array<int, 6> dst{};
  if (k < 0 || k > 2) return 0;
  std::copy(src.begin(), src.end(), dst.begin() + k);
  assert(dst[k] == 1 && dst[k + 3] == 4);
  return dst[0];
}

// rules: SLV-218
// expect: silver: assuming
int tail_of_source(int k) {
  std::array<int, 4> src{1, 2, 3, 4};
  std::array<int, 4> dst{};
  if (k < 0 || k > 4) return 0;
  auto from = src.begin();
  from += k;
  std::copy(from, src.end(), dst.begin());
  return dst[0];
}

// rules: SLV-218
// expect: silver: assuming
int from_builtin(int k) {
  int src[3] = {5, 6, 7};
  std::array<int, 5> dst{};
  if (k < 0 || k > 2) return 0;
  std::copy(std::begin(src), std::end(src), dst.begin() + k);
  assert(dst[k + 2] == 7);
  return dst[0];
}
