// pork-args: --silver
// std-trust: builtin
//
// SLV-203: a function object of the program as std::sort's comparator,
// also with a template call operator; a function comparator over a C
// array range (STN-191: a function pointer is not one of the range's
// pointer arguments).
#include <algorithm>
#include <array>
#include <vector>

struct Less {
  template <class T>
  // rules: SLV-1
  // expect: silver
  bool operator()(const T& x, const T& y) const {
    return x < y;
  }
};

struct Descending {
  // rules: SLV-1
  // expect: silver
  bool operator()(int x, int y) const { return x > y; }
};

// A field of state, read by the call operator.
struct AboveFirst {
  int m;
  // rules: SLV-1
  // expect: silver
  bool operator()(int x, int y) const { return (x > m) < (y > m); }
};

// Not an ordering on every value.
struct Remainder {
  template <class T>
  // rules: SLV-1
  // expect: silver
  bool operator()(const T& x, const T& y) const {
    return x % 3 < y;
  }
};

struct Overloaded {
  // rules: SLV-1
  // expect: silver
  bool operator()(int x, int y) const { return x < y; }
  // rules: SLV-1
  // expect: silver
  bool operator()(long x, long y) const { return x < y; }
};

// rules: SLV-1
// expect: silver
bool less_int(const int& a, const int& b) { return a < b; }

// rules: SLV-203
// expect: silver: assuming std::array::begin, std::array::end, std::array::operator[], std::sort, strict weak order 'Less::operator()'
int template_call_operator(std::array<int, 4> a) {
  std::sort(a.begin(), a.end(), Less{});
  // analyzer: core.DivideZero: CSA does not model std::sort; Silver proves the divisor is 1
  return 10 / (a[0] <= a[1] && a[1] <= a[2] && a[2] <= a[3] ? 1 : 0);
}

// rules: SLV-203
// expect: silver: assuming std::array::begin, std::array::end, std::array::operator[], std::sort, strict weak order 'Descending::operator()'
int plain_call_operator(std::array<int, 3> a) {
  std::sort(a.begin(), a.end(), Descending{});
  // analyzer: core.DivideZero: CSA does not model std::sort; Silver proves the divisor is 1
  return 10 / (a[0] >= a[2] ? 1 : 0);
}

// rules: SLV-203
// expect: stone: not silver (error): division by zero
int plain_call_operator_bad(std::array<int, 3> a) {
  std::sort(a.begin(), a.end(), Descending{});
  return 10 / (a[0] <= a[2] ? 1 : 0);
}

// rules: SLV-203
// expect: silver: assuming std::sort, std::vector size <= 16
int object_variable(std::vector<int> v) {
  if (v.size() > 4) return 0;
  Descending d;
  std::sort(v.begin(), v.end(), d);
  // analyzer: core.DivideZero: CSA does not model std::sort; Silver proves the divisor is 1
  return v.size() >= 2 ? 10 / (v[0] >= v[1] ? 1 : 0) : 0;
}

// rules: SLV-203
// expect: silver: assuming std::array::begin, std::array::end, std::array::operator[], std::sort, strict weak order 'AboveFirst::operator()'
int object_with_state(std::array<int, 3> a, int m) {
  std::sort(a.begin(), a.end(), AboveFirst{m});
  // analyzer: core.DivideZero: CSA does not model std::sort; Silver proves the divisor is 1
  return 10 / (a[0] <= m || a[2] > m ? 1 : 0);
}

// rules: SLV-203
// expect: silver: assuming std::array::begin, std::array::end, std::array::operator[], std::stable_sort
int stable_with_object(std::array<int, 3> a) {
  std::stable_sort(a.begin(), a.end(), Descending{});
  // analyzer: core.DivideZero: CSA does not model std::stable_sort; Silver proves the divisor is 1
  return 10 / (a[0] >= a[2] ? 1 : 0);
}

// rules: SLV-203
// expect: silver: assuming std::array::operator[], std::ranges::sort
int ranges_with_object(std::array<int, 3> a) {
  std::ranges::sort(a, Descending{});
  // analyzer: core.DivideZero: CSA does not model std::ranges::sort; Silver proves the divisor is 1
  return 10 / (a[0] >= a[2] ? 1 : 0);
}

// rules: SLV-203
// expect: stone: not silver (error): precondition of 'std::sort': the comparator is a strict weak ordering ([alg.sorting])
int not_an_ordering_bad(std::array<int, 3> a) {
  std::sort(a.begin(), a.end(), Remainder{});
  return 0;
}

// rules: SLV-203
// expect: stone: not silver (not supported yet): Silver does not handle std::sort with the function object Overloaded, whose call operator is overloaded or a template
int overloaded(std::array<int, 3> a) {
  std::sort(a.begin(), a.end(), Overloaded{});
  return 0;
}

// rules: STN-191, SLV-203
// expect: silver: assuming std::sort, strict weak order 'less_int'
int c_array_function() {
  int c[4] = {4, 3, 2, 1};
  std::sort(c, c + 4, less_int);
  // analyzer: core.DivideZero: CSA does not model std::sort; Silver proves the divisor is 1
  return 10 / (c[0] == 1 && c[3] == 4 ? 1 : 0);
}

struct Holder {
  int c[4];
};

// rules: STN-191, SLV-203
// expect: silver: assuming std::sort, strict weak order 'less_int'
int c_array_member_function(Holder h) {
  std::sort(h.c, h.c + 4, less_int);
  // analyzer: core.DivideZero: CSA does not model std::sort; Silver proves the divisor is 1
  return 10 / (h.c[0] <= h.c[3] ? 1 : 0);
}

// A function pointer does not make another range's pointer acceptable.
// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay
int c_array_copy(const int (&b)[4]) {
  int c[4] = {};
  std::copy(b, b + 4, c);
  return c[0];
}

// rules: SLV-1
// expect: silver
bool big(int x) { return x > 8; }

// The position std::find_if returns may be the end: with its result used,
// the function pointer still counts, and the range is refused.
// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay
int c_array_find_if() {
  int c[4] = {1, 2, 3, 4};
  return *std::find_if(c, c + 4, big);
}
