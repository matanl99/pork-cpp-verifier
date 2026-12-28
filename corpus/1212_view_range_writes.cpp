// std-trust: builtin
#include <algorithm>
#include <span>
#include <vector>

// STN-117: a std::span given as a range to a std::ranges algorithm is written
// through: the elements it refers to get what the value holds, as with
// ranges::begin(s) in the iterator form. A loan of a local stored there
// outlives the local.

// rules: STN-117
// expect: not-stone: loans: may store a loan of 'x'
void fill_param_span(std::span<int*> s) {
  int x = 0;
  int* p = &x;
  std::ranges::fill(s, p);
}

// rules: STN-117
// expect: not-stone: loans: may store a loan of 'x'
void fill_param_span_address(std::span<int*> s) {
  int x = 0;
  std::ranges::fill(s, &x);
}

// rules: STN-117
// expect: not-stone: loans: may store a loan of 'x'
void fill_local_span_over_param(std::vector<int*>& v) {
  int x = 0;
  std::span<int*> s(v);
  int* p = &x;
  std::ranges::fill(s, p);
}

// rules: STN-117
// expect: not-stone: loans: may store a loan of 'x'
void replace_param_span(std::span<int*> s) {
  int x = 0;
  int* p = &x;
  std::ranges::replace(s, nullptr, p);
}

// rules: STN-117
// expect: not-stone: loans: may store a loan of 'x'
void replace_if_param_span(std::span<int*> s) {
  int x = 0;
  int* p = &x;
  std::ranges::replace_if(s, [](int* q) { return q == nullptr; }, p);
}

// rules: STN-117
// expect: not-stone: loans: may store a loan of 'x'
void fill_const_pointees(std::span<const int*> s) {
  int x = 0;
  const int* p = &x;
  std::ranges::fill(s, p);
}

// The same through the iterator form, as before.
// rules: STN-117
// expect: not-stone: loans: may store a loan of 'x'
void fill_iterators(std::span<int*> s) {
  int x = 0;
  int* p = &x;
  std::ranges::fill(s.begin(), s.end(), p);
}

// A pointer the caller gave, or nullptr: nothing that ends with the function.
// rules: STN-117
// expect: stone: assuming
void fill_with_parameter(std::span<int*> s, int* p) { std::ranges::fill(s, p); }

// rules: STN-117
// expect: stone: assuming
void fill_with_null(std::span<int*> s) { std::ranges::fill(s, nullptr); }

// Elements that hold no loans, and algorithms that only move elements.
// rules: STN-117
// expect: stone: assuming
int fill_numbers(std::span<int> s) {
  int one = 1;
  std::ranges::fill(s, one);
  return s.empty() ? 0 : s[0];
}

// rules: STN-117
// expect: stone: assuming
void sort_pointers(std::span<int*> s) {
  std::ranges::sort(s);
  std::ranges::reverse(s);
}
