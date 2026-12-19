// pork-args: --silver
// std-trust: builtin
//
// SLV-157: std::for_each over the positions of a std::array or an owned
// array, as std::fill and std::sort are, with and without an execution
// policy. The lambda's body is proved for every element.

#include <algorithm>
#include <array>
#include <execution>

using Levels = std::array<int, 32>;

// rules: SLV-157
// expect: silver: assuming
void lift(Levels& levels) {
  std::for_each(levels.begin(), levels.end(), [](int& v) { v = std::clamp(v, 0, 200) + 50; });
}

// rules: SLV-157
// expect: silver: assuming
void lift_parallel(Levels& levels) {
  std::for_each(std::execution::par, levels.begin(), levels.end(), [](int& v) { v = std::clamp(v, 0, 200) + 50; });
}

// rules: SLV-157
// expect: silver: assuming
int count_positive(const Levels& levels) {
  int n = 0;
  std::for_each(levels.begin(), levels.end(), [&n](int v) { n = n + (v > 0 ? 1 : 0); });
  return n;
}

// rules: SLV-157
// expect: silver: assuming
void halve_owned(int (&raw)[16]) {
  std::for_each(raw, raw + 16, [](int& v) { v = v / 2; });
}

// No bound on the value: v + 50 may overflow.
// rules: SLV-157
// expect: stone: not silver (error): arithmetic overflow on signed +
void lift_unchecked(Levels& levels) {
  std::for_each(levels.begin(), levels.end(), [](int& v) { v = v + 50; });
}

// rules: SLV-157
// expect: stone: not silver (error): arithmetic overflow on signed +
void lift_unchecked_parallel(Levels& levels) {
  std::for_each(std::execution::par, levels.begin(), levels.end(), [](int& v) { v = v + 50; });
}
