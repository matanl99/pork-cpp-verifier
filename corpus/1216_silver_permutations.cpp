// pork-args: --silver --no-warnings
// std-trust: builtin
// SLV-215: next_permutation, prev_permutation and is_permutation over
// vectors of integers.
#include <algorithm>
#include <cassert>
#include <vector>

// rules: SLV-215
// expect: silver: assuming
bool next_order() {
  std::vector<int> c{1, 3, 2};
  const bool r = std::next_permutation(c.begin(), c.end());
  assert(r && c[0] == 2 && c[1] == 1 && c[2] == 3);
  return true;
}

// After the last permutation the range is sorted and the result is false.
// rules: SLV-215
// expect: silver: assuming
bool wraps_around() {
  std::vector<int> c{3, 2, 1};
  const bool r = std::next_permutation(c.begin(), c.end());
  assert(!r && c[0] == 1 && c[1] == 2 && c[2] == 3);
  return true;
}

// rules: SLV-215
// expect: skipped_one: stone: not silver (error): assertion 'c[0] == 3'
bool skipped_one() {
  std::vector<int> c{1, 3, 2};
  std::next_permutation(c.begin(), c.end());
  assert(c[0] == 3);
  return true;
}

// rules: SLV-215
// expect: silver: assuming
bool previous_of_tail() {
  std::vector<int> c{4, 1, 3, 2};
  std::prev_permutation(c.begin() + 1, c.end());
  assert(c[0] == 4 && c[1] == 1 && c[2] == 2 && c[3] == 3);
  return true;
}

// rules: SLV-215
// expect: silver: assuming
int all_orders() {
  std::vector<int> c{1, 2, 3, 4};
  int k = 1;
  while (std::next_permutation(c.begin(), c.end())) ++k;
  assert(k == 24);
  return k;
}

// rules: SLV-215
// expect: silver: assuming
bool same_multiset() {
  std::vector<int> c{1, 2, 2};
  std::vector<int> d{2, 1, 2};
  std::vector<int> e{2, 1, 1};
  bool yes = std::is_permutation(c.begin(), c.end(), d.begin());
  bool no = std::is_permutation(c.begin(), c.end(), e.begin(), e.end());
  assert(yes && !no);
  return yes;
}

// The three-iterator form reads only as many as the first range has.
// rules: SLV-215
// expect: silver: assuming
bool prefix_only() {
  std::vector<int> c{1, 2};
  std::vector<int> d{2, 1, 7};
  bool prefix = std::is_permutation(c.begin(), c.end(), d.begin());
  bool whole = std::is_permutation(c.begin(), c.end(), d.begin(), d.end());
  assert(prefix && !whole);
  return prefix;
}

// rules: SLV-215
// expect: too_short: stone: not silver (error): precondition of 'std::is_permutation': [first2, first2 + (last1 - first1)) is a valid range
bool too_short() {
  std::vector<int> c{1, 2, 3};
  std::vector<int> d{3, 1};
  return std::is_permutation(c.begin(), c.end(), d.begin());
}
