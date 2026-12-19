// pork-args: --silver
//
// SLV-157: std::for_each, std::for_each_n and std::transform in Silver, also
// with an execution policy first. Without one the calls go in the order of
// the elements ([alg.foreach]); with one, Stone has shown that no call
// writes what another reads (STN-204), so that order gives what any order
// gives, and the call is proved as the one without the policy.

// std-trust: builtin
#include <algorithm>
#include <cstddef>
#include <execution>
#include <vector>

#include <pork/annotations.hpp>

// rules: SLV-157
// expect: silver: assuming
void halve_all(std::vector<int>& v) {
  std::for_each(v.begin(), v.end(), [](int& x) { x = x / 2; });
}

// Doubling may overflow, and the proof finds it.
// rules: SLV-157
// expect: stone: not silver: arithmetic overflow on signed *
void double_all(std::vector<int>& v) {
  std::for_each(std::execution::par, v.begin(), v.end(), [](int& x) { x = x * 2; });
}

// A capture written in order, without a policy (STN-154).
// rules: SLV-157
// expect: silver: assuming
long sum_of(const std::vector<short>& v) {
  long sum = 0;
  std::for_each(v.begin(), v.end(), [&sum](short x) { sum = sum + x; });
  return sum;
}

// A capture read from every call, with a policy.
// rules: SLV-157
// expect: silver: assuming
void cap_at(std::vector<int>& v, const int& limit) {
  std::for_each(std::execution::par_unseq, v.begin(), v.end(), [&limit](int& x) {
    if (x > limit) x = limit;
  });
}

// for_each_n within the container.
// rules: SLV-157
// expect: silver: assuming
void clear_first(std::vector<int>& v, std::size_t n) {
  PORK_PRE(n <= v.size());
  std::for_each_n(std::execution::par, v.begin(), n, [](int& x) { x = 0; });
}

// for_each_n past the end.
// rules: SLV-157
// expect: stone: not silver: precondition of 'std::for_each_n': [first, last) is a valid range
void clear_three(std::vector<int>& v) {
  std::for_each_n(v.begin(), 3, [](int& x) { x = 0; });
}

// transform with a policy into a destination that is large enough.
// rules: SLV-157
// expect: silver: assuming
void halves_into(const std::vector<int>& v, std::vector<int>& out) {
  PORK_PRE(out.size() >= v.size());
  std::transform(std::execution::par, v.begin(), v.end(), out.begin(), [](int x) { return x / 2; });
}

// And into one that may be too small.
// rules: SLV-157
// expect: stone: not silver: precondition of 'std::transform': the destination holds [first, last)
void halves_unchecked(const std::vector<int>& v, std::vector<int>& out) {
  std::transform(std::execution::par, v.begin(), v.end(), out.begin(), [](int x) { return x / 2; });
}

