// std-trust: builtin
//
// STN-62: std::fill_n returns first + n and the std::ranges forms of replace
// and replace_if return last ([alg.fill], [alg.replace]): positions in their
// first argument, which borrow nothing from the value. std::iter_swap(a, b)
// swaps *a and *b ([alg.swap]): two positions of one object are allowed when
// the element type is trivially copyable, where a swap with itself is
// defined, as for std::swap.

#include <algorithm>
#include <array>
#include <string>
#include <vector>

namespace geo {
struct Point {
  int x;
  int y;
};
// rules: STN-62
// expect: stone
void swap(Point& a, Point& b) {
  int t = a.x;
  a.x = b.x;
  b.x = t;
}
}  // namespace geo

struct Cell {
  int row;
  int col;
};

// rules: STN-62
// expect: stone: std::fill_n
bool fill_prefix() {
  std::vector<int> c{1, 2, 2, 3, 2};
  auto r = std::fill_n(c.begin(), 3, 4);
  return r == c.begin() + 3;
}

// rules: STN-62
// expect: stone: std::ranges::fill_n
bool ranges_fill_prefix() {
  std::vector<int> c{1, 2, 2, 3, 2};
  auto r = std::ranges::fill_n(c.begin(), 2, 4);
  return r == c.begin() + 2;
}

// rules: STN-62
// expect: stone: std::ranges::replace
bool ranges_replace_whole() {
  std::vector<int> c{1, 2, 2, 3, 2};
  auto r = std::ranges::replace(c, 2, 9);
  return r == c.end();
}

// rules: STN-62
// expect: stone: std::ranges::replace_if
bool ranges_replace_if_iterators() {
  std::vector<int> c{1, 2, 2, 3, 2};
  auto r = std::ranges::replace_if(c.begin(), c.end(), [](int x) { return x == 2; }, 9);
  return r == c.end();
}

// rules: STN-62
// expect: not-stone: loans: changes 'c' while 'r' borrows 'c[*]' and is used later
bool fill_then_grow() {
  std::vector<int> c{1, 2, 2};
  auto r = std::fill_n(c.begin(), 2, 4);
  c.push_back(1);
  return r == c.end();
}

// rules: STN-62
// expect: not-stone: loans: the range (first, last) of 'std::ranges::replace' is 'c[*]' to 'd[*]'
bool ranges_replace_mixed() {
  std::vector<int> c{1, 2, 2};
  std::vector<int> d{1};
  auto r = std::ranges::replace(c.begin(), d.end(), 2, 9);
  return r == d.end();
}

// rules: STN-62
// expect: stone: std::iter_swap
int swap_first_two() {
  std::vector<int> c{1, 2, 3};
  std::iter_swap(c.begin(), c.begin() + 1);
  return c[0];
}

// Also when the two positions may be the same.
// rules: STN-62
// expect: stone: std::iter_swap
int swap_cells(int i) {
  std::vector<Cell> c{{1, 2}, {3, 4}};
  if (i < 0 || i > 1) return 0;
  std::iter_swap(c.begin(), c.begin() + i);
  return c[0].row;
}

// A std::string is not trivially copyable: a swap with itself moves it
// onto itself.
// rules: STN-62
// expect: not-stone: loans: iterator arguments 1 and 2 of 'std::iter_swap' may point into the same object ('c[*]')
int swap_words() {
  std::vector<std::string> c{"a", "b"};
  std::iter_swap(c.begin(), c.begin() + 1);
  return static_cast<int>(c[0].size());
}

// iter_swap calls swap(*a, *b) found by argument-dependent lookup: here the
// program's geo::swap, which would get two references to one object.
// rules: STN-62
// expect: not-stone: loans: iterator arguments 1 and 2 of 'std::iter_swap' may point into the same object ('c[*]')
int swap_points(int i) {
  std::vector<geo::Point> c{{1, 2}, {3, 4}};
  if (i < 0 || i > 1) return 0;
  std::iter_swap(c.begin(), c.begin() + i);
  return c[0].x;
}

// std::array's iterators are pointers: iter_swap swaps through both, and
// a.end() has no element to swap (STN-191).
// rules: STN-62, STN-191
// expect: not-stone: calls std::iter_swap so that it may reach 1 position from 'a.end()'
int swap_array_ends() {
  std::array<int, 3> a{1, 2, 3};
  std::iter_swap(a.begin(), a.end());
  return a[0];
}

// std::ranges::iter_swap ([iterator.cust.swap]) under the same rule.
// rules: STN-77
// expect: stone: std::ranges::iter_swap
int ranges_swap_ends() {
  std::vector<int> c{1, 2, 3};
  std::ranges::iter_swap(c.begin(), c.end() - 1);
  return c[0];
}

// rules: STN-77
// expect: stone: std::ranges::iter_swap
int ranges_swap_two_vectors() {
  std::vector<int> c{1, 2, 3};
  std::vector<int> d{4};
  std::ranges::iter_swap(c.begin(), d.begin());
  return c[0] + d[0];
}

// Through std::ranges::swap, the program's geo::swap.
// rules: STN-62
// expect: not-stone: loans: iterator arguments 1 and 2 of 'std::ranges::iter_swap' may point into the same object ('c[*]')
int ranges_swap_points() {
  std::vector<geo::Point> c{{1, 2}, {3, 4}};
  std::ranges::iter_swap(c.begin(), c.begin() + 1);
  return c[0].x;
}

// rules: STN-191
// expect: not-stone: calls std::ranges::iter_swap so that it may reach 1 position from 'a.end()', which has 0 elements from it on in its array of 3
int ranges_swap_array_ends() {
  std::array<int, 3> a{1, 2, 3};
  std::ranges::iter_swap(a.begin(), a.end());
  return a[0];
}
