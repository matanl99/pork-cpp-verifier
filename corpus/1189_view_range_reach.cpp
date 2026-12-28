// std-trust: builtin
#include <algorithm>
#include <array>
#include <ranges>
#include <span>

// STN-191: a range argument that is a view of an array has the reach of
// what it views: a std::span of static extent its extent, a std::span
// built from an array that array's length, a std::ranges::subrange built
// from two known positions of one array their distance.

// rules: STN-191
// expect: not-stone: calls std::ranges::copy so that it may reach 3 positions from 'b.begin() + 1', which has 2 elements from it on in its array of 3
int subrange_past_output() {
  std::array<int, 3> a{1, 2, 3};
  std::array<int, 3> b{};
  std::ranges::copy(std::ranges::subrange(a.begin(), a.end()), b.begin() + 1);
  return b[0];
}

// rules: STN-191
// expect: stone: assuming
int subrange_fits() {
  std::array<int, 3> a{1, 2, 3};
  std::array<int, 3> b{};
  std::ranges::copy(std::ranges::subrange(a.begin() + 1, a.end()), b.begin() + 1);
  return b[2];
}

// rules: STN-191
// expect: not-stone: calls std::ranges::copy so that it may reach 3 positions from 'b.begin() + 1', which has 2 elements from it on in its array of 3
int static_span_past_output() {
  std::array<int, 3> a{1, 2, 3};
  std::array<int, 3> b{};
  std::ranges::copy(std::span<int, 3>(a), b.begin() + 1);
  return b[0];
}

// rules: STN-191
// expect: not-stone: calls std::ranges::copy so that it may reach 3 positions from 'b.begin() + 1', which has 2 elements from it on in its array of 3
int deduced_span_past_output() {
  std::array<int, 3> a{1, 2, 3};
  std::array<int, 3> b{};
  std::ranges::copy(std::span(a), b.begin() + 1);
  return b[0];
}

// A span of dynamic extent built here from a std::array views all of it.
// rules: STN-191
// expect: not-stone: calls std::ranges::copy so that it may reach 3 positions from 'b.begin() + 1', which has 2 elements from it on in its array of 3
int dynamic_span_of_array_past_output() {
  std::array<int, 3> a{1, 2, 3};
  std::array<int, 3> b{};
  std::ranges::copy(std::span<int>(a), b.begin() + 1);
  return b[0];
}

// rules: STN-191
// expect: stone: assuming
int static_span_fits() {
  std::array<int, 3> a{1, 2, 3};
  std::array<int, 4> b{};
  std::ranges::copy(std::span<int, 3>(a), b.begin() + 1);
  return b[3];
}

// A span parameter of static extent has that many elements.
// rules: STN-191
// expect: not-stone: calls std::ranges::copy so that it may reach 3 positions from 'b.begin() + 1', which has 2 elements from it on in its array of 3
int span_parameter_past_output(std::span<const int, 3> s) {
  std::array<int, 3> b{};
  std::ranges::copy(s, b.begin() + 1);
  return b[0];
}

// A span parameter of dynamic extent has a length known only at run time:
// Silver's question.
// rules: STN-191
// expect: stone: assuming
int dynamic_span_parameter(std::span<const int> s) {
  std::array<int, 3> b{};
  std::ranges::copy(s, b.begin() + 1);
  return b[0];
}

// A subrange from a run-time position has a run-time length.
// rules: STN-191
// expect: stone: assuming
int subrange_run_time(int k) {
  std::array<int, 3> a{1, 2, 3};
  std::array<int, 3> b{};
  if (k < 0 || k > 3) return 0;
  std::ranges::copy(std::ranges::subrange(a.begin() + k, a.end()), b.begin() + 1);
  return b[0];
}

// Two views as the inputs of a merge reach both lengths together.
// rules: STN-191
// expect: not-stone: calls std::ranges::merge so that it may reach 4 positions from 'out.begin()', which has 3 elements from it on in its array of 3
int merge_of_views_past_output() {
  std::array<int, 2> a{1, 3};
  std::array<int, 2> b{2, 4};
  std::array<int, 3> out{};
  std::ranges::merge(std::span(a), std::ranges::subrange(b.begin(), b.end()), out.begin());
  return out[0];
}

// A subrange of the whole array has its length.
// rules: STN-191
// expect: not-stone: calls std::ranges::copy so that it may reach 3 positions from 'b.begin() + 1', which has 2 elements from it on in its array of 3
int subrange_of_array_past_output() {
  std::array<int, 3> a{1, 2, 3};
  std::array<int, 3> b{};
  std::ranges::copy(std::ranges::subrange(a), b.begin() + 1);
  return b[0];
}

// rules: STN-191
// expect: stone: assuming
int subrange_of_array_fits() {
  std::array<int, 3> a{1, 2, 3};
  std::array<int, 4> b{};
  std::ranges::copy(std::ranges::subrange(a), b.begin() + 1);
  return b[3];
}

// A span of a pointer and a constant count has count elements.
// rules: STN-191
// expect: not-stone: calls std::ranges::copy so that it may reach 3 positions from 'b.begin() + 1', which has 2 elements from it on in its array of 3
int span_of_pointer_and_count_past_output() {
  std::array<int, 3> a{1, 2, 3};
  std::array<int, 3> b{};
  std::ranges::copy(std::span<int>(a.data(), 3), b.begin() + 1);
  return b[0];
}

// rules: STN-191
// expect: stone: assuming
int span_of_pointer_and_count_fits() {
  std::array<int, 3> a{1, 2, 3};
  std::array<int, 3> b{};
  std::ranges::copy(std::span<int>(a.data(), 2), b.begin() + 1);
  return b[2];
}

// A span of two known positions has their distance.
// rules: STN-191
// expect: not-stone: calls std::ranges::copy so that it may reach 3 positions from 'b.begin() + 1', which has 2 elements from it on in its array of 3
int span_of_two_positions_past_output() {
  std::array<int, 3> a{1, 2, 3};
  std::array<int, 3> b{};
  std::ranges::copy(std::span<int>(a.begin(), a.end()), b.begin() + 1);
  return b[0];
}

// A count known only at run time is Silver's question.
// rules: STN-191
// expect: stone: assuming
int span_of_pointer_and_run_time_count(unsigned n) {
  std::array<int, 3> a{1, 2, 3};
  std::array<int, 3> b{};
  if (n > 2) return 0;
  std::ranges::copy(std::span<int>(a.data(), n), b.begin() + 1);
  return b[0];
}
