// std-trust: builtin
#include <algorithm>
#include <array>
#include <cassert>

// [alg.min.max]: min_element and max_element return last only when the
// range is empty. Over known positions of one array with first before last,
// or a range argument of a nonzero length in its type, the result is an
// element and may be read through (STN-89, STN-191). An empty or unknown
// range may still give last.

// rules: STN-89
// expect: stone: assuming
int min_of_c_array() {
  int c[4] = {4, 3, 2, 1};
  const auto r = std::min_element(c, c + 4);
  return *r;
}

// rules: STN-89
// expect: stone: assuming
int max_of_std_array() {
  std::array<int, 4> c{4, 3, 2, 1};
  const auto r = std::max_element(c.begin(), c.end());
  return *r;
}

// rules: STN-89
// expect: stone: assuming
int min_of_std_begin_end() {
  int c[3] = {4, 3, 2};
  return *std::min_element(std::begin(c), std::end(c));
}

// rules: STN-89
// expect: stone: assuming
int max_of_part() {
  std::array<int, 4> c{4, 3, 2, 1};
  return *std::max_element(c.begin() + 1, c.begin() + 3);
}

// rules: STN-89
// expect: stone: assuming
int min_with_comparator() {
  int c[4] = {4, 3, 2, 1};
  return *std::min_element(c, c + 4, [](int a, int b) { return a < b; });
}

// rules: STN-89
// expect: stone: assuming
int ranges_min_of_std_array() {
  const std::array<int, 4> c{4, 3, 2, 1};
  return *std::ranges::min_element(c);
}

// rules: STN-89
// expect: stone: assuming
int ranges_max_of_iterators() {
  std::array<int, 4> c{4, 3, 2, 1};
  return *std::ranges::max_element(c.begin(), c.end());
}

// An empty range gives last: at the end, nothing to read.
// rules: STN-89
// expect: not-stone: loans: dereferences
int min_of_empty_at_end() {
  std::array<int, 4> c{4, 3, 2, 1};
  return *std::min_element(c.end(), c.end());
}

// An empty range inside the array gives last, an element of the array:
// reading it is defined, as before.
// rules: STN-89
// expect: stone: assuming
int min_of_empty_inside() {
  std::array<int, 4> c{4, 3, 2, 1};
  return *std::min_element(c.begin() + 2, c.begin() + 2);
}

// rules: STN-89
// expect: not-stone: loans: dereferences
int ranges_min_of_empty_array(const std::array<int, 0>& c) {
  return *std::ranges::min_element(c);
}

// find may give last also over a nonempty range: whether it does is
// Silver's, as for a class iterator (STN-39); Stone says so in a note.
// rules: STN-89, STN-39
// expect: stone: assuming
int find_of_std_array() {
  std::array<int, 4> c{4, 3, 2, 1};
  return *std::find(c.begin(), c.end(), 9);
}

// STN-130: an assert gives no knowledge after it (it is gone with NDEBUG):
// the position may still be last, which is Silver's (STN-39), as without
// the assert.
// rules: STN-89, STN-130, STN-39
// expect: stone: assuming
int find_asserted() {
  std::array<int, 4> c{4, 3, 2, 1};
  const auto r = std::find(c.begin(), c.end(), 2);
  assert(r != c.end());
  return *r;
}
