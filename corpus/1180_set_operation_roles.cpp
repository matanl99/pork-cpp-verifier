// std-trust: builtin
//
// STN-4, STN-62: std::set_symmetric_difference gets the roles of
// std::set_union, and the std::ranges set operations and std::ranges::includes
// are trusted, with roles for their iterator forms ([alg.set.operations],
// [includes]). The two inputs are intervals, each in one object; the output
// shall not overlap either input.

#include <algorithm>
#include <functional>
#include <iterator>
#include <vector>

// rules: STN-4, STN-62
// expect: stone: std::set_symmetric_difference
bool symmetric_difference() {
  std::vector<int> c{1, 2, 2, 4};
  std::vector<int> d{2, 3, 4};
  std::vector<int> o(7);
  auto r = std::set_symmetric_difference(c.begin(), c.end(), d.begin(), d.end(), o.begin());
  return r == o.begin() + 3;
}

// rules: STN-62
// expect: not-stone: loans: iterator arguments 1 and 5 of 'std::set_symmetric_difference' may point into the same object ('c[*]')
bool symmetric_difference_into_input() {
  std::vector<int> c{1, 2, 2, 4, 0, 0};
  std::vector<int> d{2, 3, 4};
  auto r = std::set_symmetric_difference(c.begin(), c.begin() + 4, d.begin(), d.end(), c.begin());
  return r == c.end();
}

// rules: STN-4, STN-62
// expect: stone: std::ranges::set_union
int ranges_union_iterators() {
  std::vector<int> c{4, 2, 1};
  std::vector<int> d{3, 2};
  std::vector<int> o(5);
  std::ranges::set_union(c.begin(), c.end(), d.begin(), d.end(), o.begin(), std::greater<>{});
  return o[0];
}

// rules: STN-4, STN-62
// expect: stone: std::ranges::set_intersection
int ranges_intersection_whole() {
  std::vector<int> c{1, 2, 3};
  std::vector<int> d{2, 3, 4};
  std::vector<int> o(3);
  std::ranges::set_intersection(c, d, o.begin());
  return o[0];
}

// rules: STN-4, STN-62
// expect: stone: std::ranges::set_symmetric_difference
int ranges_symmetric_difference_appends() {
  std::vector<int> c{1, 2};
  std::vector<int> d{2, 3};
  std::vector<int> o;
  std::ranges::set_symmetric_difference(c, d, std::back_inserter(o));
  return static_cast<int>(o.size());
}

// rules: STN-62
// expect: not-stone: loans: iterator arguments 1 and 5 of 'std::ranges::set_difference' may point into the same object ('c[*]')
int ranges_difference_into_input() {
  std::vector<int> c{1, 2, 2, 4, 0, 0};
  std::vector<int> d{2, 3, 4};
  std::ranges::set_difference(c.begin(), c.begin() + 4, d.begin(), d.end(), c.begin() + 1);
  return c[0];
}

// rules: STN-62
// expect: not-stone: loans: operands 'c' and 'c[*]' of the call to 'std::ranges::set_difference' may be the same object
int ranges_difference_whole_into_input() {
  std::vector<int> c{1, 2, 2, 4, 0, 0};
  std::vector<int> d{2, 3, 4};
  std::ranges::set_difference(c, d, c.begin() + 1);
  return c[0];
}

// rules: STN-62
// expect: not-stone: loans: the range (first, last) of 'std::ranges::set_symmetric_difference' is 'c[*]' to 'd[*]'
int ranges_mixed_range() {
  std::vector<int> c{1, 2};
  std::vector<int> d{2, 3};
  std::vector<int> o(4);
  std::ranges::set_symmetric_difference(c.begin(), d.end(), d.begin(), d.end(), o.begin());
  return o[0];
}

// Both inputs may be the same range.
// rules: STN-4, STN-62
// expect: stone: std::ranges::includes
bool ranges_includes_itself() {
  std::vector<int> c{1, 2, 3};
  return std::ranges::includes(c.begin(), c.end(), c.begin(), c.end(), std::less<>{});
}

// rules: STN-4, STN-62
// expect: stone: std::ranges::includes
bool ranges_includes_whole() {
  std::vector<int> c{1, 2, 3};
  std::vector<int> d{2, 3};
  return std::ranges::includes(c, d);
}

// rules: STN-62
// expect: not-stone: loans: the range (first, last) of 'std::ranges::includes' is 'c[*]' to 'd[*]'
bool ranges_includes_mixed() {
  std::vector<int> c{1, 2, 3};
  std::vector<int> d{2, 3};
  return std::ranges::includes(c.begin(), d.end(), d.begin(), d.end());
}
