// pork-args: --silver --no-warnings
// std-trust: builtin
// SLV-208: partial_sort, nth_element and is_sorted by their
// postconditions; the parts the standard leaves open are not proved.
#include <algorithm>
#include <array>
#include <cassert>
#include <functional>
#include <vector>

// rules: SLV-208
// expect: silver: assuming
bool two_smallest() {
  std::vector<int> c{5, 1, 4, 2, 3};
  std::partial_sort(c.begin(), c.begin() + 2, c.end());
  assert(c[0] == 1 && c[1] == 2);
  return true;
}

// rules: SLV-208
// expect: rest_open: stone: not silver (error): assertion 'c[2] == 3'
bool rest_open() {
  std::vector<int> c{5, 1, 4, 2, 3};
  std::partial_sort(c.begin(), c.begin() + 2, c.end());
  assert(c[2] == 3);
  return true;
}

// rules: SLV-208, SLV-167
// expect: silver: assuming
bool largest_first() {
  std::array<int, 4> c{1, 4, 2, 3};
  std::partial_sort(c.begin(), c.begin() + 1, c.end(), std::greater<>{});
  assert(c[0] == 4);
  return true;
}

// rules: SLV-208
// expect: silver: assuming
bool median() {
  std::vector<int> c{5, 1, 4, 2, 3};
  std::nth_element(c.begin(), c.begin() + 2, c.end());
  assert(c[2] == 3 && c[0] <= 3 && c[1] <= 3 && c[3] >= 3 && c[4] >= 3);
  return true;
}

// rules: SLV-208
// expect: neighbours_open: stone: not silver (error): assertion 'c[0] == 1'
bool neighbours_open() {
  std::vector<int> c{5, 1, 4, 2, 3};
  std::nth_element(c.begin(), c.begin() + 2, c.end());
  assert(c[0] == 1);
  return true;
}

// rules: SLV-208
// expect: silver: assuming
bool sorted_check() {
  std::vector<int> c{1, 2, 2, 3};
  bool up = std::is_sorted(c.begin(), c.end());
  bool down = std::is_sorted(c.begin(), c.end(), std::greater<>{});
  assert(up && !down);
  return up;
}

// rules: SLV-208
// expect: silver: assuming std::nth_element, std::vector size <= 16
int second_smallest(std::vector<int>& c) {
  if (c.size() < 3) return 0;
  std::nth_element(c.begin(), c.begin() + 1, c.end());
  return c[1];
}
