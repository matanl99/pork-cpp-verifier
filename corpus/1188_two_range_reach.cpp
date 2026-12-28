// std-trust: builtin
#include <algorithm>
#include <array>
#include <execution>
#include <functional>

// STN-191: how far the output of a std algorithm with two input ranges
// reaches. merge writes both ranges, set_union and set_symmetric_difference
// at most both, set_intersection and the two-range std::ranges::transform
// at most the shorter one, set_difference at most the first;
// partition_copy writes each output at most as far as its input, and
// for_each_n reaches its count. A constant reach past a std::array is
// undefined whatever the elements are.

// rules: STN-191
// expect: not-stone: calls std::merge so that it may reach 4 positions from 'out.begin()', which has 3 elements from it on in its array of 3
int merge_past_output() {
  std::array<int, 2> a{1, 3};
  std::array<int, 2> b{2, 4};
  std::array<int, 3> out{};
  std::merge(a.begin(), a.end(), b.begin(), b.end(), out.begin());
  return out[0];
}

// rules: STN-191
// expect: stone: assuming
int merge_fits() {
  std::array<int, 2> a{1, 3};
  std::array<int, 2> b{2, 4};
  std::array<int, 4> out{};
  std::merge(a.begin(), a.end(), b.begin(), b.end(), out.begin());
  return out[3];
}

// rules: STN-191, STN-204
// expect: not-stone: calls std::merge so that it may reach 4 positions from 'out.begin()', which has 3 elements from it on in its array of 3
int merge_seq_past_output() {
  std::array<int, 2> a{1, 3};
  std::array<int, 2> b{2, 4};
  std::array<int, 3> out{};
  std::merge(std::execution::seq, a.begin(), a.end(), b.begin(), b.end(), out.begin());
  return out[0];
}

// rules: STN-191
// expect: not-stone: calls std::ranges::merge so that it may reach 4 positions from 'out.begin()', which has 3 elements from it on in its array of 3
int ranges_merge_past_output() {
  std::array<int, 2> a{1, 3};
  std::array<int, 2> b{2, 4};
  std::array<int, 3> out{};
  std::ranges::merge(a, b, out.begin());
  return out[0];
}

// rules: STN-191
// expect: not-stone: calls std::ranges::merge so that it may reach 4 positions from 'out.begin()', which has 3 elements from it on in its array of 3
int ranges_merge_iterators_past_output() {
  std::array<int, 2> a{1, 3};
  std::array<int, 2> b{2, 4};
  std::array<int, 3> out{};
  std::ranges::merge(a.begin(), a.end(), b.begin(), b.end(), out.begin());
  return out[0];
}

// rules: STN-191
// expect: not-stone: calls std::set_union so that it may reach 4 positions from 'out.begin()', which has 3 elements from it on in its array of 3
int set_union_past_output() {
  std::array<int, 2> a{1, 3};
  std::array<int, 2> b{2, 4};
  std::array<int, 3> out{};
  std::set_union(a.begin(), a.end(), b.begin(), b.end(), out.begin());
  return out[0];
}

// rules: STN-191
// expect: not-stone: calls std::set_symmetric_difference so that it may reach 4 positions from 'out.begin()', which has 3 elements from it on in its array of 3
int set_symmetric_difference_past_output() {
  std::array<int, 2> a{1, 3};
  std::array<int, 2> b{2, 4};
  std::array<int, 3> out{};
  std::set_symmetric_difference(a.begin(), a.end(), b.begin(), b.end(), out.begin());
  return out[0];
}

// rules: STN-191
// expect: not-stone: calls std::ranges::set_union so that it may reach 4 positions from 'out.begin()', which has 3 elements from it on in its array of 3
int ranges_set_union_past_output() {
  std::array<int, 2> a{1, 3};
  std::array<int, 2> b{2, 4};
  std::array<int, 3> out{};
  std::ranges::set_union(a, b, out.begin());
  return out[0];
}

// The intersection needs room for the shorter range only.
// rules: STN-191
// expect: stone: assuming
int set_intersection_fits_shorter() {
  std::array<int, 2> a{1, 3};
  std::array<int, 3> b{1, 2, 3};
  std::array<int, 2> out{};
  std::set_intersection(a.begin(), a.end(), b.begin(), b.end(), out.begin());
  return out[0];
}

// rules: STN-191
// expect: not-stone: calls std::set_intersection so that it may reach 2 positions from 'out.begin()', which has 1 element from it on in its array of 1
int set_intersection_past_output() {
  std::array<int, 2> a{1, 3};
  std::array<int, 3> b{1, 2, 3};
  std::array<int, 1> out{};
  std::set_intersection(a.begin(), a.end(), b.begin(), b.end(), out.begin());
  return out[0];
}

// The difference needs room for the first range only.
// rules: STN-191
// expect: stone: assuming
int set_difference_fits_first() {
  std::array<int, 3> a{1, 2, 3};
  std::array<int, 4> b{1, 2, 3, 4};
  std::array<int, 3> out{};
  std::set_difference(a.begin(), a.end(), b.begin(), b.end(), out.begin());
  return out[0];
}

// rules: STN-191
// expect: not-stone: calls std::set_difference so that it may reach 3 positions from 'out.begin()', which has 2 elements from it on in its array of 2
int set_difference_past_output() {
  std::array<int, 3> a{1, 2, 3};
  std::array<int, 2> b{2, 4};
  std::array<int, 2> out{};
  std::set_difference(a.begin(), a.end(), b.begin(), b.end(), out.begin());
  return out[0];
}

// rules: STN-191
// expect: not-stone: calls std::ranges::transform so that it may reach 3 positions from 'out.begin()', which has 2 elements from it on in its array of 2
int ranges_transform_two_past_output() {
  std::array<int, 3> a{1, 2, 3};
  std::array<int, 4> b{1, 2, 3, 4};
  std::array<int, 2> out{};
  std::ranges::transform(a, b, out.begin(), std::plus<>{});
  return out[0];
}

// rules: STN-191
// expect: stone: assuming
int ranges_transform_two_fits_shorter() {
  std::array<int, 3> a{1, 2, 3};
  std::array<int, 4> b{1, 2, 3, 4};
  std::array<int, 3> out{};
  std::ranges::transform(a, b, out.begin(), std::plus<>{});
  return out[2];
}

// rules: STN-191
// expect: not-stone: calls std::ranges::transform so that it may reach 3 positions from 'out.begin()', which has 2 elements from it on in its array of 2
int ranges_transform_two_iterators_past_output() {
  std::array<int, 3> a{1, 2, 3};
  std::array<int, 4> b{1, 2, 3, 4};
  std::array<int, 2> out{};
  std::ranges::transform(a.begin(), a.end(), b.begin(), b.end(), out.begin(), std::plus<>{});
  return out[0];
}

// rules: STN-191
// expect: not-stone: calls std::for_each_n so that it may reach 5 positions from 'c.begin()', which has 4 elements from it on in its array of 4
int for_each_n_past_array() {
  std::array<int, 4> c{};
  std::for_each_n(c.begin(), 5, [](int& x) { x = 1; });
  return c[0];
}

// rules: STN-191
// expect: stone: assuming
int for_each_n_fits() {
  std::array<int, 4> c{};
  std::for_each_n(c.begin(), 4, [](int& x) { x = 1; });
  return c[3];
}

// A count known only at run time is Silver's question.
// rules: STN-191
// expect: stone: assuming
int for_each_n_run_time(int n) {
  std::array<int, 4> c{};
  std::for_each_n(c.begin(), n, [](int& x) { x = 1; });
  return c[0];
}

// rules: STN-191
// expect: not-stone: calls std::ranges::for_each_n so that it may reach 5 positions from 'c.begin()', which has 4 elements from it on in its array of 4
int ranges_for_each_n_past_array() {
  std::array<int, 4> c{};
  std::ranges::for_each_n(c.begin(), 5, [](int& x) { x = 1; });
  return c[0];
}

// rules: STN-191
// expect: not-stone: calls std::partition_copy so that it may reach 3 positions from 'yes.begin()', which has 2 elements from it on in its array of 2
int partition_copy_past_output() {
  std::array<int, 3> a{1, 2, 3};
  std::array<int, 2> yes{};
  std::array<int, 3> no{};
  std::partition_copy(a.begin(), a.end(), yes.begin(), no.begin(), [](int x) { return x % 2 == 0; });
  return yes[0];
}

// partition_copy is not trusted yet, so a call that fits is not Stone
// either; the reach is checked first, so the calls above name it.
// rules: STN-191
// expect: not-stone: calls 'std::partition_copy<int *, int *, int *
int partition_copy_fits() {
  std::array<int, 3> a{1, 2, 3};
  std::array<int, 3> yes{};
  std::array<int, 3> no{};
  std::partition_copy(a.begin(), a.end(), yes.begin(), no.begin(), [](int x) { return x % 2 == 0; });
  return yes[0] + no[0];
}

// rules: STN-191
// expect: not-stone: calls std::ranges::partition_copy so that it may reach 3 positions from 'no.begin()', which has 2 elements from it on in its array of 2
int ranges_partition_copy_past_output() {
  std::array<int, 3> a{1, 2, 3};
  std::array<int, 3> yes{};
  std::array<int, 2> no{};
  std::ranges::partition_copy(a, yes.begin(), no.begin(), [](int x) { return x % 2 == 0; });
  return no[0];
}
