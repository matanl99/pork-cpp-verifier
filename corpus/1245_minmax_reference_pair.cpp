// std-trust: builtin
#include <algorithm>
#include <array>
#include <utility>

// STN-39: the result of std::minmax(a, b) and std::ranges::minmax(a, b), a
// pair of const references to a and b, may be kept in a local with the loans
// of both; a temporary argument dangles. The members of std::minmax_element
// over a std::array or a built-in array known not to be empty are elements,
// as min_element's result is.

// rules: STN-39
// expect: stone: assuming
bool pair_of_references() {
  const int lo = 1;
  const int hi = 2;
  const auto r = std::minmax(hi, lo);
  return r.first == 1 && r.second == 2;
}

// rules: STN-39
// expect: stone: assuming
bool ranges_minmax_members() {
  int lo = 4;
  int hi = 9;
  auto r = std::ranges::minmax(hi, lo);
  return r.min == 4 && r.max == 9;
}

// rules: STN-39
// expect: not-stone: loans: 'r' borrows a temporary that is destroyed at the end of the full-expression
int temporary_argument() {
  int b = 2;
  auto r = std::minmax(5, b);
  return r.second;
}

// rules: STN-39
// expect: not-stone: loans: 'r' borrows a temporary that is destroyed at the end of the full-expression
int ranges_temporary_argument() {
  int b = 2;
  auto r = std::ranges::minmax(b, 5);
  return r.max;
}

// rules: STN-39
// expect: not-stone: local variable 's' has type pair<const int &, const int &> (template argument const int & of std::pair<const int &, const int &> is not a value type)
int copy_of_the_pair() {
  int a = 1;
  int b = 2;
  auto r = std::minmax(a, b);
  auto s = r;
  return s.first;
}

// rules: STN-39
// expect: stone: assuming
bool array_minmax_element() {
  std::array<int, 4> c{3, 1, 3, 1};
  const auto r = std::minmax_element(c.begin(), c.end());
  return *r.first == 1 && *r.second == 3;
}

// rules: STN-39
// expect: stone: assuming
int builtin_array_ranges_minmax_element() {
  int c[3] = {3, 1, 2};
  auto r = std::ranges::minmax_element(c);
  return *r.min + *r.max;
}

// rules: STN-39
// expect: not-stone: loans: dereferences a pointer, which may be null
int empty_array_minmax_element() {
  std::array<int, 0> c{};
  auto r = std::minmax_element(c.begin(), c.end());
  return *r.first;
}

// rules: STN-39
// expect: not-stone: loans: dereferences a pointer, which may be null
int member_reassigned() {
  std::array<int, 3> c{3, 1, 2};
  auto r = std::minmax_element(c.begin(), c.end());
  r.first = nullptr;
  return *r.first;
}
