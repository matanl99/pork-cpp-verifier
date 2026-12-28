// std-trust: builtin
#include <algorithm>
#include <span>
#include <vector>

// STN-117: a std::ranges algorithm does not assign to its range argument, so
// a std::span given as one borrows none of the values: they are copied into
// the elements. The result of std::ranges::fill is a position in its range.

// rules: STN-117
// expect: stone: assuming
int fill_span_literal(std::span<int> s) {
  std::ranges::fill(s, 1);
  return s.empty() ? 0 : s[0];
}

// rules: STN-117
// expect: stone: assuming
int replace_span_literals(std::span<int> s) {
  std::ranges::replace(s, 0, 1);
  return s.empty() ? 0 : s[0];
}

// rules: STN-117
// expect: stone: assuming
int replace_if_span_literal(std::span<int> s) {
  std::ranges::replace_if(s, [](int x) { return x == 0; }, 1);
  return s.empty() ? 0 : s[0];
}

// rules: STN-117
// expect: stone: assuming
int fill_result_of_range(std::vector<int>& v) {
  auto e = std::ranges::fill(v, 3);
  return e == v.end() ? 0 : 1;
}

// rules: STN-117
// expect: stone: assuming
int fill_result_of_span(std::span<int> s) {
  auto e = std::ranges::fill(s, 2);
  return e == s.end() ? 0 : 1;
}

// rules: STN-117
// expect: stone: assuming
int fill_result_of_iterators(std::vector<int>& v) {
  auto e = std::ranges::fill(v.begin(), v.end(), 3);
  return e == v.end() ? 0 : 1;
}

// The result is a position in the range: a change of the vector after it
// is still seen.
// rules: STN-117
// expect: not-stone: loans: changes 'w' while 'e' borrows 'w[*]'
bool fill_result_after_growth() {
  std::vector<int> w(2);
  auto e = std::ranges::fill(w, 3);
  w.push_back(1);
  return e == w.end();
}

// A loan of a local into the elements is still rejected.
// rules: STN-117
// expect: not-stone: loans: may store a loan of 'x'
void fill_span_with_local_address(std::span<int*> s) {
  int x = 0;
  std::ranges::fill(s, &x);
}
