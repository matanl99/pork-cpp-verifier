// std-trust: builtin
#include <algorithm>
#include <array>
#include <numeric>
#include <vector>

// A std::array's iterator is a pointer. A std algorithm reaches from it as
// far as a range given with it, a count, or the one position it names. With
// a constant reach and a position Stone knows, a reach past the array is
// undefined whatever the elements are (STN-191).

// rules: STN-191
// expect: not-stone: calls std::fill_n so that it may reach 6 positions from 'cells.begin()', which has 5 elements from it on in its array of 5
int fill_too_many() {
  std::array<int, 5> cells{};
  std::fill_n(cells.begin(), 6, 7);
  return cells[0];
}

// rules: STN-191
// expect: stone: assuming
int fill_all() {
  std::array<int, 5> cells{};
  std::fill_n(cells.begin(), 5, 7);
  return cells[4];
}

// rules: STN-191
// expect: not-stone: calls std::copy_n so that it may reach 4 positions from 'into.begin()', which has 3 elements from it on in its array of 3
int copy_count_past_output() {
  std::array<int, 6> from{1, 2, 3, 4, 5, 6};
  std::array<int, 3> into{};
  std::copy_n(from.begin(), 4, into.begin());
  return into[0];
}

// The output of copy needs room for the whole input range.
// rules: STN-191
// expect: not-stone: calls std::copy so that it may reach 4 positions from 'into.begin() + 2', which has 3 elements from it on in its array of 5
int copy_into_offset() {
  std::array<int, 4> from{1, 2, 3, 4};
  std::array<int, 5> into{};
  std::copy(from.begin(), from.end(), into.begin() + 2);
  return into[0];
}

// rules: STN-191
// expect: stone: assuming
int copy_into_offset_fits() {
  std::array<int, 4> from{1, 2, 3, 4};
  std::array<int, 5> into{};
  std::copy(from.begin(), from.end(), into.begin() + 1);
  return into[4];
}

// rules: STN-191
// expect: not-stone: calls std::ranges::copy so that it may reach 4 positions from 'into.begin()', which has 3 elements from it on in its array of 3
int ranges_copy_whole_array() {
  std::array<int, 4> from{1, 2, 3, 4};
  std::array<int, 3> into{};
  std::ranges::copy(from, into.begin());
  return into[0];
}

// The second range of equal and of swap_ranges is as long as the first.
// rules: STN-191
// expect: not-stone: calls std::equal so that it may reach 4 positions from 'second.begin()', which has 3 elements from it on in its array of 3
bool equal_short_second() {
  std::array<int, 4> first{1, 2, 3, 4};
  std::array<int, 3> second{1, 2, 3};
  return std::equal(first.begin(), first.end(), second.begin());
}

// rules: STN-191
// expect: not-stone: calls std::swap_ranges so that it may reach 2 positions from 'right.begin() + 2', which has 1 element from it on in its array of 3
int swap_past_end() {
  std::array<int, 2> left{1, 2};
  std::array<int, 3> right{3, 4, 5};
  std::swap_ranges(left.begin(), left.end(), right.begin() + 2);
  return left[0];
}

// copy_backward fills the positions before its third argument.
// rules: STN-191
// expect: not-stone: calls std::copy_backward so that it may reach 3 positions back from 'into.begin() + 2', which has 2 elements before it in its array of 4
int copy_backward_before_start() {
  std::array<int, 3> from{1, 2, 3};
  std::array<int, 4> into{};
  std::copy_backward(from.begin(), from.end(), into.begin() + 2);
  return into[0];
}

// rules: STN-191
// expect: not-stone: calls std::partial_sum so that it may reach 3 positions from 'sums.begin() + 1', which has 2 elements from it on in its array of 3
int partial_sum_offset() {
  std::array<int, 3> values{1, 2, 3};
  std::array<int, 3> sums{};
  std::partial_sum(values.begin(), values.end(), sums.begin() + 1);
  return sums[0];
}

// rules: STN-191
// expect: not-stone: calls std::iter_swap so that it may reach 1 position from 'pair.end()', which has 0 elements from it on in its array of 2
int swap_with_end() {
  std::array<int, 2> pair{1, 2};
  std::array<int, 2> other{3, 4};
  std::iter_swap(pair.end(), other.begin());
  return pair[0];
}

// A constant step out of the array is undefined in itself ([expr.add]).
// rules: STN-39
// expect: not-stone: steps a std::array iterator to position 6 of an array of 3
int sort_past_end() {
  std::array<int, 3> values{3, 1, 2};
  std::sort(values.begin(), values.begin() + 6);
  return values[0];
}

// A reach or a position known only at run time is Silver's question, as for
// a std::vector's iterator (STN-39).
// rules: STN-39, STN-191
// expect: stone: assuming
int fill_run_time_count(int n) {
  std::array<int, 5> cells{};
  if (n < 0 || n > 5) return 0;
  std::fill_n(cells.begin(), n, 7);
  return cells[0];
}

// rules: STN-191
// expect: stone: assuming
int vector_fill(int n) {
  std::vector<int> cells(5);
  if (n < 0 || n > 5) return 0;
  std::fill_n(cells.begin(), n, 7);
  return cells[0];
}
