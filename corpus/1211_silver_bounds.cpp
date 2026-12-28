// pork-args: --silver --no-warnings
// std-trust: builtin
// SLV-209: std::lower_bound and std::upper_bound need a partitioned range,
// not a sorted one, and give the first position where the test flips.
#include <algorithm>
#include <cassert>
#include <vector>

// rules: SLV-209
// expect: silver: assuming
bool lower_of_repeated() {
  std::vector<int> c{1, 2, 2, 3};
  auto it = std::lower_bound(c.begin(), c.end(), 2);
  long d = it - c.begin();
  assert(d == 1 && *it == 2);
  return true;
}

// rules: SLV-209
// expect: silver: assuming
bool upper_of_repeated() {
  std::vector<int> c{1, 2, 2, 3};
  auto it = std::upper_bound(c.begin(), c.end(), 2);
  long d = it - c.begin();
  assert(d == 3);
  return true;
}

// rules: SLV-209
// expect: silver: assuming
bool past_the_largest() {
  std::vector<int> c{1, 2, 2, 3};
  auto it = std::lower_bound(c.begin(), c.end(), 9);
  assert(it == c.end());
  return true;
}

// Unsorted, but partitioned with respect to e < 0.
// rules: SLV-209
// expect: silver: assuming
bool unsorted_but_partitioned() {
  std::vector<int> c{4, 1, 2, 2};
  auto it = std::lower_bound(c.begin(), c.end(), 0);
  assert(it == c.begin());
  return true;
}

// rules: SLV-209
// expect: not_partitioned: stone: not silver (error): precondition of 'std::lower_bound': [first, last) is partitioned with respect to e < value
bool not_partitioned() {
  std::vector<int> c{4, 1, 2, 2};
  auto it = std::lower_bound(c.begin(), c.end(), 2);
  return it == c.begin();
}

// -0.0 is equivalent to 0.0: the first equivalent element.
// rules: SLV-209
// expect: silver: assuming
bool signed_zero() {
  std::vector<double> c{-0.0, 0.0, 1.0};
  auto it = std::lower_bound(c.begin(), c.end(), 0.0);
  assert(it == c.begin());
  return true;
}

// The end is found as a position, and dereferencing it is the finding.
// rules: SLV-209
// expect: past_the_end: stone: not silver (error): precondition of 'std::vector::iterator::operator*': it != end()
bool past_the_end() {
  std::vector<int> c{1, 2, 2, 3};
  auto it = std::upper_bound(c.begin(), c.end(), 3);
  return *it == 3;
}
