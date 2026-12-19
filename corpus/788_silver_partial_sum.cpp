// pork-args: --silver
// std-trust: builtin
// SLV-112: std::partial_sum(first, last, d_first) ([partial.sum]): the
// running sums, in order, into a separate destination or in place.
#include <array>
#include <cassert>
#include <numeric>
#include <pork/annotations.hpp>
#include <vector>

// The prefixes of the squares 1, 4, 9, 16, their end and their sum.
// rules: SLV-112
// expect: silver: std::partial_sum
int square_prefixes() {
  std::vector<int> v{1, 4, 9, 16};
  std::vector<int> out(4);
  auto e = std::partial_sum(v.begin(), v.end(), out.begin());
  assert(e == out.end());
  assert(out[0] == 1 && out[1] == 5 && out[2] == 14 && out[3] == 30);
  int total = std::accumulate(out.begin(), out.end(), 0);
  assert(total == 50);
  return out[3];
}

// In place, d_first == first.
// rules: SLV-112
// expect: silver: std::partial_sum
int in_place() {
  std::array<int, 4> v{1, 4, 9, 16};
  std::partial_sum(v.begin(), v.end(), v.begin());
  assert(v[0] == 1 && v[1] == 5 && v[2] == 14 && v[3] == 30);
  return v[3];
}

// rules: SLV-112
// expect: stone: not silver: assertion 'v[3] == 29'
int in_place_wrong_last() {
  std::array<int, 4> v{1, 4, 9, 16};
  std::partial_sum(v.begin(), v.end(), v.begin());
  assert(v[3] == 29);
  return v[3];
}

// rules: SLV-112, SLV-134
// expect: silver: std::partial_sum
int empty_range() {
  std::array<int, 4> v{1, 4, 9, 16};
  std::array<int, 4> out{};
  auto e = std::partial_sum(v.begin(), v.begin(), out.begin());
  assert(e == out.begin() && out[0] == 0);
  return v[0];
}

// rules: SLV-112
// expect: silver: std::partial_sum
int one_element() {
  std::array<int, 1> v{7};
  std::partial_sum(v.begin(), v.end(), v.begin());
  assert(v[0] == 7);
  return v[0];
}

// Up to 8 values masked to 0..15: no prefix exceeds 120.
// rules: SLV-112
// expect: silver: std::partial_sum
int masked(std::vector<int> v) {
  PORK_PRE(v.size() <= 8);
  for (int& x : v) x = x & 15;
  std::partial_sum(v.begin(), v.end(), v.begin());
  if (!v.empty()) assert(v.back() <= 120);
  return 0;
}

// rules: SLV-112
// expect: stone: not silver: precondition of 'std::partial_sum': the destination holds [first, last)
int destination_too_short() {
  std::vector<int> steps{1, 2, 3};
  std::vector<int> out(2);
  std::partial_sum(steps.begin(), steps.end(), out.begin());
  return out[0];
}

// The last sum is 2000000000, but the one before it overflows.
// rules: SLV-112
// expect: stone: not silver: arithmetic overflow on signed +
int overflow_in_the_middle() {
  std::array<int, 3> v{2000000000, 2000000000, -2000000000};
  std::partial_sum(v.begin(), v.end(), v.begin());
  return v[2];
}
