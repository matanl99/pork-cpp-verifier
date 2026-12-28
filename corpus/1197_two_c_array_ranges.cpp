// std-trust: builtin
#include <algorithm>
#include <vector>

// STN-191: one range of each of two distinct C arrays given to one std
// function (`std::includes(c, c + 4, d, d + 3)`) counts as the arrays'
// positions, as one range of one array does. Two ranges of the same array,
// an array reached through a reference (two names may be one object), a
// third pointer argument (an output Stone cannot bound) and a reversed
// range stay refused; a returned position into either array is the loan
// model's (it may be the end).

// rules: STN-191
// expect: stone: assuming
bool includes_two_arrays() {
  int c[4] = {1, 2, 2, 4};
  int d[3] = {2, 3, 4};
  return !std::includes(c, c + 4, d, d + 3);
}

// rules: STN-191
// expect: stone: assuming
bool union_into_vector() {
  int c[4] = {1, 2, 2, 4};
  int d[3] = {2, 3, 4};
  std::vector<int> o(7);
  auto r = std::set_union(c, c + 4, d, d + 3, o.begin());
  return r == o.begin() + 5;
}

// rules: STN-191
// expect: stone: assuming
bool equal_two_arrays() {
  const int c[3] = {1, 2, 3};
  const int d[3] = {1, 2, 3};
  return std::equal(std::begin(c), std::end(c), std::begin(d), std::end(d));
}

struct Two {
  int a[3];
  int b[2];
};

// Two fields of one local: two arrays.
// rules: STN-191
// expect: stone: assuming
bool fields_of_a_local() {
  Two t{{1, 2, 3}, {2, 3}};
  return std::includes(t.a, t.a + 3, t.b, t.b + 2);
}

// rules: STN-191
// expect: stone: assuming
bool ranges_includes() {
  int c[4] = {1, 2, 2, 4};
  int d[3] = {2, 2, 4};
  return std::ranges::includes(c, c + 4, d, d + 3);
}

// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay
bool same_array() {
  int c[4] = {1, 2, 2, 4};
  return std::includes(c, c + 4, c, c + 2);
}

// r names c: different keys, one object.
// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay
bool through_local_reference() {
  int c[4] = {1, 2, 2, 4};
  int (&r)[4] = c;
  return std::includes(c, c + 4, r, r + 2);
}

// A caller may pass one array for both.
// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay
bool reference_parameters(const int (&a)[4], const int (&b)[4]) {
  return std::includes(a, a + 4, b, b + 2);
}

// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay
int union_into_array() {
  int c[2] = {1, 3};
  int d[2] = {2, 4};
  int e[4] = {};
  std::set_union(c, c + 2, d, d + 2, e);
  return e[0];
}

// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay
bool reversed_second() {
  int c[4] = {1, 2, 2, 4};
  int d[3] = {2, 3, 4};
  return std::includes(c, c + 4, d + 3, d);
}

// The returned positions may be the ends. (The four-iterator call also
// matches std.txt's mismatch(iterator,iterator,iterator,any) line, whose
// second pair is no range, so the decay is refused before that.)
// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay
int mismatch_read() {
  int c[3] = {1, 2, 3};
  int d[3] = {1, 5, 3};
  auto r = std::mismatch(c, c + 3, d, d + 3);
  return *r.first;
}
