// pork-args: --silver
// std-trust: builtin
//
// SLV-204: std::ranges::sort and std::ranges::stable_sort over an iterator
// pair (also pointers into a C array, STN-191) and over a std::span.
#include <algorithm>
#include <array>
#include <functional>
#include <span>
#include <vector>

struct P {
  int k;
  int w;
};

// rules: SLV-204
// expect: silver: assuming std::ranges::sort, std::vector size <= 16
int vector_iterators(std::vector<int> v) {
  if (v.size() > 4) return 0;
  std::ranges::sort(v.begin(), v.end());
  // analyzer: core.DivideZero: CSA does not model std::ranges::sort; Silver proves the divisor is 1
  return v.size() >= 2 ? 10 / (v[0] <= v[1] ? 1 : 0) : 0;
}

// rules: SLV-204
// expect: silver: assuming std::array::begin, std::array::end, std::array::operator[], std::ranges::sort
int array_iterators(std::array<int, 3> a) {
  std::ranges::sort(a.begin(), a.end());
  // analyzer: core.DivideZero: CSA does not model std::ranges::sort; Silver proves the divisor is 1
  return 10 / (a[0] <= a[1] && a[1] <= a[2] ? 1 : 0);
}

// rules: SLV-204
// expect: stone: not silver (error): division by zero
int array_iterators_bad(std::array<int, 3> a) {
  std::ranges::sort(a.begin(), a.end());
  return 10 / (a[0] >= a[2] ? 1 : 0);
}

// rules: STN-191, SLV-204
// expect: silver: assuming std::ranges::sort
int c_array_pointers() {
  int c[4] = {4, 3, 2, 1};
  std::ranges::sort(c, c + 4);
  // analyzer: core.DivideZero: CSA does not model std::ranges::sort; Silver proves the divisor is 1
  return 10 / (c[0] == 1 && c[3] == 4 ? 1 : 0);
}

// Part of the array: the first element stays.
// rules: STN-191, SLV-204
// expect: silver: assuming std::ranges::sort
int c_array_part() {
  int c[4] = {4, 3, 2, 1};
  std::ranges::sort(c + 1, c + 4);
  // analyzer: core.DivideZero: CSA does not model std::ranges::sort; Silver proves the divisor is 1
  return 10 / (c[0] == 4 && c[1] == 1 ? 1 : 0);
}

// rules: STN-191
// expect: not-stone: pointer arithmetic or ordering: +
int c_array_reversed() {
  int c[4] = {4, 3, 2, 1};
  std::ranges::sort(c + 4, c);
  return 0;
}

// rules: SLV-204
// expect: stone: not silver (error): precondition of 'std::ranges::sort': [first, last) is a valid range
int vector_reversed(std::vector<int> v) {
  std::ranges::sort(v.end(), v.begin());
  return 0;
}

// rules: SLV-204
// expect: silver: assuming std::array::begin, std::array::end, std::array::operator[], std::ranges::stable_sort
int stable_iterators_descending(std::array<int, 3> a) {
  std::ranges::stable_sort(a.begin(), a.end(), std::ranges::greater{});
  // analyzer: core.DivideZero: CSA does not model std::ranges::stable_sort; Silver proves the divisor is 1
  return 10 / (a[0] >= a[2] ? 1 : 0);
}

// rules: SLV-204
// expect: silver: assuming std::array::begin, std::array::end, std::array::operator[], std::ranges::sort
int iterators_with_comparator(std::array<int, 3> a) {
  std::ranges::sort(a.begin(), a.end(), [](int x, int y) { return x > y; });
  // analyzer: core.DivideZero: CSA does not model std::ranges::sort; Silver proves the divisor is 1
  return 10 / (a[0] >= a[2] ? 1 : 0);
}

// rules: SLV-204
// expect: silver: assuming std::array::begin, std::array::end, std::array::operator[], std::ranges::sort
int iterators_with_projection(std::array<P, 3> a) {
  std::ranges::sort(a.begin(), a.end(), {}, &P::k);
  // analyzer: core.DivideZero: CSA does not model std::ranges::sort; Silver proves the divisor is 1
  return 10 / (a[0].k <= a[2].k ? 1 : 0);
}

// rules: SLV-204
// expect: silver: assuming std::ranges::sort, type std::span
int whole_span() {
  int buf[4] = {4, 3, 2, 1};
  std::span<int> s(buf);
  std::ranges::sort(s);
  // analyzer: core.DivideZero: CSA does not model std::ranges::sort; Silver proves the divisor is 1
  return 10 / (buf[0] == 1 && buf[3] == 4 ? 1 : 0);
}

// rules: SLV-204
// expect: silver: assuming std::ranges::sort, std::vector size <= 16
int span_of_vector(std::vector<int> v) {
  if (v.size() > 4) return 0;
  std::span s(v);
  std::ranges::sort(s);
  // analyzer: core.DivideZero: CSA does not model std::ranges::sort; Silver proves the divisor is 1
  return v.size() >= 2 ? 10 / (v[0] <= v[1] ? 1 : 0) : 0;
}

// rules: SLV-204
// expect: stone: not silver (error): division by zero
int span_descending_bad() {
  int buf[3] = {1, 2, 3};
  std::span<int> s(buf);
  std::ranges::sort(s, std::ranges::greater{});
  return 10 / (buf[0] == 1 ? 1 : 0);
}

// rules: SLV-204
// expect: silver: assuming std::ranges::sort, type std::span
int span_by_field() {
  P buf[2] = {{2, 0}, {1, 0}};
  std::span<P> s(buf);
  std::ranges::sort(s, {}, &P::k);
  // analyzer: core.DivideZero: CSA does not model std::ranges::sort; Silver proves the divisor is 1
  return 10 / (buf[0].k == 1 ? 1 : 0);
}

// rules: SLV-204
// expect: stone: not silver (not supported yet): Silver does not handle std::ranges::sort with these arguments
int temporary_subspan(std::vector<int> v) {
  if (v.size() < 2 || v.size() > 4) return 0;
  std::span<int> s(v);
  std::ranges::sort(s.subspan(1));
  return 0;
}

// STN-191: a std::ranges algorithm over pointers into an array only when
// its result is discarded: std::ranges::find returns a position that may
// be the end.
// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay
int c_array_find_read() {
  int c[4] = {1, 2, 3, 4};
  return *std::ranges::find(c, c + 4, 9);
}

// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay
int c_array_sort_result_read() {
  int c[4] = {4, 3, 2, 1};
  auto e = std::ranges::sort(c, c + 4);
  return *(e - 1);
}

// rules: STN-191, SLV-204
// expect: silver: assuming std::ranges::sort
int c_array_sort_cast_to_void() {
  int c[4] = {4, 3, 2, 1};
  (void)std::ranges::sort(c, c + 4);
  // analyzer: core.DivideZero: CSA does not model std::ranges::sort; Silver proves the divisor is 1
  return 10 / (c[0] == 1 ? 1 : 0);
}
