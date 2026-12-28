// std-trust: builtin
#include <algorithm>
#include <array>
#include <iterator>
#include <vector>

// STN-191: the middle of partial_sort, nth_element, inplace_merge and rotate
// over a built-in array, a constant position inside the range (a + k,
// std::next(a, k)). STN-39: std::ranges::next steps an iterator as
// std::next; with a bound, [i, bound) is a range. The result position of
// std::ranges::is_sorted_until, counted with std::ranges::distance.

// rules: STN-191
// expect: stone: assuming
int partial_sort_head() {
  int c[4] = {4, 3, 2, 1};
  std::partial_sort(c, c + 2, c + 4);
  return c[0] + c[1];
}

// rules: STN-191
// expect: stone: assuming
int nth_element_next() {
  int c[5] = {5, 1, 4, 2, 3};
  std::nth_element(c, std::next(c, 2), std::end(c));
  return c[2];
}

// rules: STN-191
// expect: stone: assuming
int inplace_merge_halves() {
  int c[4] = {1, 3, 2, 4};
  std::inplace_merge(std::begin(c), std::begin(c) + 2, std::end(c));
  return c[1];
}

// rules: STN-191
// expect: stone: assuming
int rotate_by_one() {
  int c[3] = {1, 2, 3};
  std::rotate(c, std::next(c), c + 3);
  return c[0];
}

// rules: STN-191
// expect: not-stone: calls std::partial_sort with a range of 'c' from element 4 to element 2: the end lies before the start
int middle_past_last() {
  int c[4] = {4, 3, 2, 1};
  std::partial_sort(c, c + 4, c + 2);
  return c[0];
}

// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay
int middle_variable(int k) {
  int c[4] = {4, 3, 2, 1};
  std::partial_sort(c, c + k, c + 4);
  return c[0];
}

// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay
int middle_in_another_array() {
  int c[4] = {4, 3, 2, 1};
  int d[4] = {4, 3, 2, 1};
  std::nth_element(c, d + 2, c + 4);
  return c[0];
}

// rules: STN-39
// expect: stone: assuming
int ranges_next_middle() {
  std::vector<int> c{1, 3, 2, 4};
  std::ranges::inplace_merge(c, std::ranges::next(std::ranges::begin(c), 2));
  return c[1];
}

// rules: STN-39
// expect: not-stone: loans: the range (first, last) of 'std::ranges::next' is 'c[*]' to 'd[*]', which are not known to be the same object
int ranges_next_bound_of_another() {
  std::array<int, 4> c{1, 2, 3, 4};
  std::array<int, 4> d{1, 2, 3, 4};
  return *std::ranges::next(c.begin(), 1, d.end());
}

// rules: STN-39
// expect: stone: assuming
long sorted_prefix_length() {
  std::array<int, 4> c{1, 2, 4, 3};
  const auto r = std::ranges::is_sorted_until(c);
  return std::ranges::distance(c.begin(), r);
}
