// std-trust: builtin
//
// STN-4, STN-62: std::sort_heap and std::is_heap are trusted, and they and the
// std::ranges iterator forms of make_heap, push_heap, pop_heap, sort_heap and
// is_heap have roles ([alg.heap.operations], [is.heap]): [first, last) is an
// interval in one object. The std::ranges forms return last, a position in
// the range.

#include <algorithm>
#include <array>
#include <functional>
#include <iterator>
#include <vector>

// rules: STN-4, STN-62
// expect: stone: std::sort_heap
bool sorts_a_heap() {
  std::vector<int> c{1, 5, 3};
  std::sort_heap(c.begin(), c.end(), std::greater<>{});
  return c[0] == 5;
}

// rules: STN-4, STN-62
// expect: stone: std::is_heap
bool is_a_heap() {
  std::vector<int> c{5, 1, 3};
  return std::is_heap(c.begin(), c.end());
}

// rules: STN-4, STN-62
// expect: stone: std::is_heap
bool c_array_is_a_heap() {
  int c[3] = {5, 1, 3};
  return std::is_heap(std::begin(c), std::end(c));
}

// rules: STN-62
// expect: not-stone: loans: the range (first, last) of 'std::is_heap' is 'c[*]' to 'd[*]'
bool is_heap_mixed() {
  std::vector<int> c{5, 1, 3};
  std::vector<int> d{1};
  return std::is_heap(c.begin(), d.end());
}

// rules: STN-4, STN-62
// expect: stone: std::ranges::pop_heap
bool ranges_pop() {
  std::array<int, 5> c{5, 4, 3, 1, 2};
  auto r = std::ranges::pop_heap(c.begin(), c.end());
  return r == c.end() && c[4] == 5;
}

// rules: STN-4, STN-62
// expect: stone: std::ranges::push_heap
bool ranges_push() {
  std::vector<int> c{5, 4, 6};
  auto r = std::ranges::push_heap(c.begin(), c.end());
  return r == c.end();
}

// rules: STN-4, STN-62
// expect: stone: std::ranges::make_heap
bool ranges_make() {
  std::vector<int> c{1, 5, 3};
  auto r = std::ranges::make_heap(c.begin(), c.end(), std::less<>{});
  return r == c.end();
}

// rules: STN-4, STN-62
// expect: stone: std::ranges::sort_heap
bool ranges_sort() {
  std::vector<int> c{5, 1, 3};
  auto r = std::ranges::sort_heap(c.begin(), c.end());
  return r == c.end();
}

// rules: STN-4, STN-62
// expect: stone: std::ranges::is_heap
bool ranges_is_heap() {
  std::vector<int> c{5, 1, 3};
  return std::ranges::is_heap(c.begin(), c.end());
}

// rules: STN-62
// expect: not-stone: loans: the range (first, last) of 'std::ranges::sort_heap' is 'c[*]' to 'd[*]'
bool ranges_sort_mixed() {
  std::vector<int> c{5, 1, 3};
  std::vector<int> d{1};
  auto r = std::ranges::sort_heap(c.begin(), d.end());
  return r == d.end();
}

// The result borrows the range.
// rules: STN-62
// expect: not-stone: loans: changes 'c' while 'r' borrows 'c[*]' and is used later
bool ranges_make_then_grow() {
  std::vector<int> c{1, 5, 3};
  auto r = std::ranges::make_heap(c.begin(), c.end());
  c.push_back(1);
  return r == c.end();
}
