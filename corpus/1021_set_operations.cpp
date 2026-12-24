// pork-args: --silver
// std-trust: builtin
#include <algorithm>
#include <cassert>
#include <iterator>
#include <vector>

// rules: SLV-95
// expect: silver: assuming
void common() {
  const std::vector<int> a{1, 1, 2, 4}, b{1, 1, 1, 4, 5};
  std::vector<int> d{9, 0, 0, 0};
  auto last = std::set_intersection(a.begin(), a.end(), b.begin(), b.end(), d.begin() + 1);
  assert(last == d.end());
  assert(d[0] == 9 && d[1] == 1 && d[2] == 1 && d[3] == 4);
}

// rules: SLV-95
// expect: silver: assuming
void united() {
  const std::vector<int> a{1, 1, 3}, b{0, 1, 4};
  std::vector<int> d{9};
  std::set_union(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(d));
  assert(d.size() == 6 && d[0] == 9 && d[1] == 0 && d[2] == 1 && d[3] == 1 && d[4] == 3 && d[5] == 4);
}

// rules: SLV-95
// expect: silver: assuming
void remaining() {
  const std::vector<int> a{1, 1, 2, 4}, b{0, 1, 2};
  std::vector<int> d(2);
  auto last = std::set_difference(a.begin(), a.end(), b.begin(), b.end(), d.begin());
  assert(last == d.end() && d[0] == 1 && d[1] == 4);
}

// rules: SLV-95
// expect: silver: assuming
void nothing() {
  const std::vector<int> a{2}, b{3}, empty;
  std::vector<int> d;
  std::set_intersection(a.begin(), a.end(), b.begin(), b.end(), d.begin());
  std::set_difference(a.begin(), a.end(), a.begin(), a.end(), d.begin());
  std::set_union(empty.begin(), empty.end(), b.begin(), b.end(), std::back_inserter(d));
  assert(d.size() == 1 && d[0] == 3);
}

// rules: SLV-95
// expect: stone: not silver: precondition of 'std::set_intersection': second range is sorted
void unsorted() {
  const std::vector<int> a, b{2, 1};
  std::vector<int> d;
  std::set_intersection(a.begin(), a.end(), b.begin(), b.end(), d.begin());
}

// rules: SLV-95
// expect: stone: not silver: precondition of 'std::set_union': destination has room
void too_short() {
  const std::vector<int> a{1}, b{2};
  std::vector<int> d(1);
  std::set_union(a.begin(), a.end(), b.begin(), b.end(), d.begin());
}

// rules: STN-77
// expect: not-stone: loans: iterator arguments
void overlap(std::vector<int>& a, const std::vector<int>& b) {
  std::set_difference(a.begin(), a.end(), b.begin(), b.end(), a.begin());
}
