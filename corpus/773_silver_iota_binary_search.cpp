// pork-args: --silver
// std-trust: builtin
//
// SLV-167: std::iota, std::binary_search and std::sort with std::less or
// std::greater, over a std::array.

#include <algorithm>
#include <array>
#include <climits>
#include <functional>
#include <numeric>
#include <pork/annotations.hpp>

// rules: SLV-167
// expect: silver
int expect_value(int x, int wanted) {
  PORK_PRE(x == wanted);
  return x;
}

// rules: SLV-167
// expect: silver: assuming
int numbered() {
  std::array<int, 4> a{};
  std::iota(a.begin(), a.end(), 5);
  return expect_value(a[3], 8);
}

// The increment after the last element overflows.
// rules: SLV-167
// expect: stone: not silver: arithmetic overflow on signed +
int numbered_to_max() {
  std::array<int, 2> a{};
  std::iota(a.begin(), a.end(), INT_MAX - 1);
  return a[1];
}

// rules: SLV-167
// expect: silver: assuming
int largest_first() {
  std::array<int, 4> a{3, 1, 4, 2};
  std::sort(a.begin(), a.end(), std::greater<int>());
  return expect_value(a[0], 4) + expect_value(a[3], 1);
}

// rules: SLV-167
// expect: stone: not silver: precondition of 'expect_value'
int largest_first_wrong() {
  std::array<int, 4> a{3, 1, 4, 2};
  std::sort(a.begin(), a.end(), std::greater<>{});
  return expect_value(a[0], 1);
}

// rules: SLV-167
// expect: silver: assuming
int smallest_first() {
  std::array<int, 3> a{3, 1, 2};
  std::sort(a.begin(), a.end(), std::less<>{});
  return expect_value(a[0], 1);
}

// rules: SLV-167
// expect: silver: assuming
int lookups() {
  const std::array<int, 4> a{1, 3, 5, 7};
  int found = std::binary_search(a.begin(), a.end(), 5) ? 1 : 0;
  int missing = std::binary_search(a.begin(), a.end(), 4) ? 1 : 0;
  return expect_value(found, 1) + expect_value(missing, 0);
}

// rules: SLV-167
// expect: stone: not silver: precondition of 'std::binary_search': [first, last) is partitioned with respect to value
bool lookup_unsorted(int k) {
  const std::array<int, 4> a{4, 1, 7, 2};
  return std::binary_search(a.begin(), a.end(), k);
}
