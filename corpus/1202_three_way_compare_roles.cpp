// std-trust: builtin
#include <algorithm>
#include <array>
#include <compare>
#include <vector>

// STN-77: std::lexicographical_compare_three_way ([alg.three.way]) reads
// [first1, last1) and [first2, last2), as std::lexicographical_compare does;
// both ranges may be the same. Its comparison is a call of its own.

// rules: STN-77
// expect: stone: assuming
bool vectors_before() {
  std::vector<int> c{1, 2};
  std::vector<int> d{1, 3};
  return std::lexicographical_compare_three_way(c.begin(), c.end(), d.begin(), d.end()) < 0;
}

// rules: STN-77
// expect: stone: assuming
bool arrays_before() {
  std::array<int, 2> c{1, 2};
  std::array<int, 2> d{1, 3};
  return std::lexicographical_compare_three_way(c.begin(), c.end(), d.begin(), d.end()) < 0;
}

// rules: STN-77
// expect: stone: assuming
bool equal_to_itself() {
  std::vector<int> c{1, 2};
  return std::lexicographical_compare_three_way(c.begin(), c.end(), c.begin(), c.end()) == 0;
}

// rules: STN-77
// expect: stone: assuming
bool before_with_comparison() {
  std::vector<int> c{1, 2};
  std::vector<int> d{1, 3};
  return std::lexicographical_compare_three_way(c.begin(), c.end(), d.begin(), d.end(),
                                                [](int a, int b) { return a <=> b; }) < 0;
}

// A range from two objects.
// rules: STN-62
// expect: not-stone: loans: the range (first, last) of 'std::lexicographical_compare_three_way' is 'c[*]' to 'd[*]'
bool mixed_range() {
  std::vector<int> c{1, 2};
  std::vector<int> d{1, 3};
  return std::lexicographical_compare_three_way(c.begin(), d.end(), d.begin(), c.end()) < 0;
}

// An end position kept across a change of its vector.
// rules: STN-62
// expect: not-stone: loans: changes 'c' while 'e' borrows 'c[*]'
bool end_kept_across_push() {
  std::vector<int> c{1, 2};
  std::vector<int> d{1, 3};
  auto e = c.end();
  c.push_back(4);
  return std::lexicographical_compare_three_way(c.begin(), e, d.begin(), d.end()) < 0;
}
