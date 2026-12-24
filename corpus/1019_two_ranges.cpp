// pork-args: --silver
// std-trust: builtin
#include <algorithm>
#include <cassert>
#include <vector>

// rules: SLV-95
// expect: silver: assuming
void prefixes(int x) {
  const std::vector<int> a{x}, b{x, 2}, empty;
  assert(std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end()));
  assert(!std::lexicographical_compare(b.begin(), b.end(), a.begin(), a.end()));
  assert(!std::lexicographical_compare(empty.begin(), empty.end(), empty.begin(), empty.end()));
}

// rules: SLV-95
// expect: silver: assuming
void first_difference(int x, int y) {
  const std::vector<int> a{1, x, 9}, b{1, y, 4};
  bool less = std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end());
  assert(less == (x < y));
}

// rules: SLV-95
// expect: silver: assuming
void repeated() {
  const std::vector<int> a{1, 2, 2, 3}, b{2, 2}, c{2, 2, 2}, empty;
  assert(std::includes(a.begin(), a.end(), b.begin(), b.end()));
  assert(!std::includes(a.begin(), a.end(), c.begin(), c.end()));
  assert(std::includes(a.begin(), a.end(), empty.begin(), empty.end()));
  assert(!std::includes(empty.begin(), empty.end(), a.begin(), a.end()));
}

// rules: SLV-95
// expect: stone: not silver: precondition of 'std::includes': first range is sorted
bool unsorted_first() {
  const std::vector<int> a{2, 1}, b;
  return std::includes(a.begin(), a.end(), b.begin(), b.end());
}

// rules: SLV-95
// expect: stone: not silver: precondition of 'std::includes': second range is sorted
bool unsorted_second() {
  const std::vector<int> a, b{2, 1};
  return std::includes(a.begin(), a.end(), b.begin(), b.end());
}

// rules: SLV-95
// expect: stone: not silver: assertion
void wrong_order() {
  const std::vector<int> a{7}, b{7, 1};
  assert(std::lexicographical_compare(b.begin(), b.end(), a.begin(), a.end()));
}
