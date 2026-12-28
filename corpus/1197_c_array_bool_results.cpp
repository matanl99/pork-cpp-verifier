// std-trust: builtin
#include <algorithm>

// STN-191: a range of pointers into a C array, with a comparator that is a
// function or as a std::ranges algorithm, counts as the array's positions
// when the call's result is no position: discarded, a bool
// (next_permutation, is_sorted, binary_search), or the `found` of a
// std::ranges::in_found_result read alone ([algorithms.results]: `in` is
// last). A position the call returns may be the end and stays refused.

// rules: STN-191
// expect: stone
bool less_int(const int& x, const int& y) { return x < y; }

// rules: STN-191
// expect: stone: assuming
bool permutation_with_function(void) {
  int c[3] = {1, 3, 2};
  const bool r = std::next_permutation(c, c + 3, less_int);
  return r;
}

// rules: STN-191
// expect: stone: assuming
bool sorted_with_function(void) {
  int c[3] = {1, 2, 3};
  return std::is_sorted(c, c + 3, less_int) && std::binary_search(c, c + 3, 2, less_int);
}

// rules: STN-191
// expect: stone: assuming
bool ranges_found_through_local(void) {
  int c[3] = {1, 3, 2};
  auto r = std::ranges::next_permutation(c, c + 3);
  return r.found;
}

// rules: STN-191
// expect: stone: assuming
bool ranges_found_at_the_call(void) {
  int c[3] = {1, 3, 2};
  return std::ranges::prev_permutation(c, c + 3).found;
}

// rules: STN-191
// expect: stone: assuming
bool ranges_bool_result(void) {
  int c[3] = {1, 2, 3};
  return std::ranges::is_sorted(c, c + 3);
}

// `in` of the result is last, a position past the elements.
// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay
int ranges_in_is_read(void) {
  int c[3] = {1, 3, 2};
  auto r = std::ranges::next_permutation(c, c + 3);
  return r.found ? *(r.in - 1) : 0;
}

// A position the call returns may be the end.
// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay
int find_with_function(void) {
  int c[3] = {1, 3, 2};
  const int* p = std::min_element(c, c + 3, less_int);
  return *p;
}
