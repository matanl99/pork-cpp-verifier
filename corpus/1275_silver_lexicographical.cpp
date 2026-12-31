// pork-args: --silver
// std-trust: builtin
#include <algorithm>
#include <array>
#include <cassert>
#include <compare>
#include <deque>
#include <functional>
#include <iterator>
#include <vector>

// rules: SLV-95
// expect: silver: assuming
void shorter_under_greater() {
  const std::array<int, 2> left{8, 2};
  const std::array<int, 3> right{8, 2, 1};
  // expect-warning: the initialisation of 'precedes' has no effect
  const bool precedes = std::lexicographical_compare(left.begin(), left.end(), right.begin(), right.end(),
                                                     std::greater<>{});
  assert(precedes);
}

// rules: SLV-95
// expect: silver: assuming
void descending() {
  const std::deque<int> first{5, 7, 3}, second{5, 4};
  const bool before = std::lexicographical_compare(first.begin(), first.end(), second.begin(), second.end(),
                                                  std::greater<int>{});
  assert(before);
}

// rules: SLV-95
// expect: silver: assuming
void neither_precedes() {
  const std::array<int, 0> a{};
  const std::array<int, 0> b{};
  const bool earlier = std::ranges::lexicographical_compare(a, b);
  assert(!earlier);
}

// rules: SLV-95
// expect: silver: assuming
void whole_arrays() {
  int warm[3]{12, 14, 17};
  int cold[2]{12, 11};
  const bool earlier = std::ranges::lexicographical_compare(warm, cold, std::ranges::greater{});
  assert(earlier);
}

// rules: SLV-95
// expect: silver: assuming
void array_pairs() {
  int first[2]{3, 5};
  int second[2]{3, 4};
  const bool earlier = std::lexicographical_compare(std::begin(first), std::end(first),
                                                   std::begin(second), std::end(second));
  assert(!earlier);
}

// rules: SLV-95
// expect: silver: assuming
void paired_ranges() {
  const std::vector<int> a{9, 3}, b{9, 3, 4};
  const bool longer_first = std::ranges::lexicographical_compare(b.begin(), b.end(), a.begin(), a.end());
  assert(!longer_first);
}

// rules: SLV-95, SLV-203
// expect: silver: assuming
void equivalent_head() {
  const std::vector<int> a{7, 8}, b{6, 12};
  const bool before = std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(),
                                                  [](int x, int y) { return x / 4 < y / 4; });
  assert(before);
}

// rules: SLV-1
// expect: silver
bool lower_score(int x, int y) { return x < y; }

// rules: SLV-95, SLV-203
// expect: silver: assuming
void named_order() {
  const std::vector<int> a{}, b{8};
  const bool before = std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), lower_score);
  assert(before);
}

struct ByUnits {
  // rules: SLV-1
  // expect: silver
  bool operator()(int x, int y) const { return x % 10 < y % 10; }
};

// rules: SLV-95, SLV-203
// expect: silver: assuming
void units() {
  const std::vector<int> a{24, 15}, b{14, 6};
  const bool before = std::ranges::lexicographical_compare(a, b, ByUnits{});
  assert(before);
}

// rules: SLV-95, SLV-60
// expect: silver: assuming
void shorter_three_way() {
  const std::vector<int> a{9}, b{9, 4};
  const auto order = std::lexicographical_compare_three_way(a.begin(), a.end(), b.begin(), b.end());
  assert(order < 0);
}

// rules: SLV-95, SLV-60
// expect: silver: assuming
void reverse_three_way() {
  const std::vector<int> a{4, 8}, b{4, 9};
  const auto order = std::lexicographical_compare_three_way(a.begin(), a.end(), b.begin(), b.end(),
                                                           [](int x, int y) { return y <=> x; });
  assert(order > 0);
}

// rules: SLV-95
// expect: stone: not silver (error): assertion
void wrong_answer() {
  const std::array<int, 2> a{1, 7}, b{1, 3};
  // expect-warning: the initialisation of 'before' has no effect
  const bool before = std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), std::less<>{});
  assert(before);
}

// rules: SLV-95, SLV-203
// expect: stone: not silver (error): precondition of 'std::lexicographical_compare': the comparator is a strict weak ordering
bool bad_across_ranges() {
  const std::vector<int> a{2}, b{6};
  return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(),
                                      [](int x, int y) { return x < y || (x == 6 && y == 2); });
}

// rules: SLV-95, STN-191
// expect: silver: assuming
void raw_subranges() {
  int a[3]{9, 4, 7};
  int b[4]{2, 4, 7, 1};
  const bool prefix = std::lexicographical_compare(a + 1, a + 3, b + 1, b + 4);
  assert(prefix);
}

// rules: SLV-95, SLV-131
// expect: silver: assuming
void empty_tail() {
  std::vector<int> a{1, 2}, b{};
  const bool before = std::lexicographical_compare(b.begin(), b.end(), a.data() + a.size(), a.data() + a.size());
  assert(!before);
}

// rules: SLV-95, SLV-60
// expect: silver: assuming
void three_way_equal() {
  const std::vector<int> a{4, 3}, b{4, 3};
  const auto order = std::lexicographical_compare_three_way(a.begin(), a.end(), b.begin(), b.end(),
                                                           std::compare_three_way{});
  assert(order == 0);
}

// rules: SLV-95
// expect: stone: not silver (error): precondition of 'std::lexicographical_compare'
bool reversed_first() {
  const std::vector<int> a{7}, b{};
  return std::lexicographical_compare(a.end(), a.begin(), b.begin(), b.end());
}

// A comparison after conversion to unsigned would put -1 after 2.
// rules: SLV-95
// expect: stone: not silver (not supported yet): Silver does not handle std::lexicographical_compare with a converting comparator
bool converting_order() {
  const std::vector<int> a{-1}, b{2};
  return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), std::less<unsigned>{});
}
