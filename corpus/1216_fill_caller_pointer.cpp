// std-trust: builtin
#include <algorithm>
#include <span>
#include <vector>

// STN-117: fill, fill_n and replace only copy the value into the elements:
// a pointer the caller gave can be written into the caller's elements, and
// nothing is written through it or through what the old elements point to.

// rules: STN-117
// expect: stone: assuming
void fill_vector(std::vector<int*>& v, int* p) { std::fill(v.begin(), v.end(), p); }

// rules: STN-117
// expect: stone: assuming
void fill_span(std::span<int*> s, int* p) { std::fill(s.begin(), s.end(), p); }

// rules: STN-117
// expect: stone: assuming
void ranges_fill_vector(std::vector<int*>& v, int* p) { std::ranges::fill(v, p); }

// rules: STN-117
// expect: stone: assuming
void ranges_fill_vector_iterators(std::vector<int*>& v, int* p) { std::ranges::fill(v.begin(), v.end(), p); }

// rules: STN-117
// expect: stone: assuming
void fill_n_vector(std::vector<int*>& v, int* p) { std::fill_n(v.begin(), v.empty() ? 0 : 1, p); }

// rules: STN-117
// expect: stone: assuming
void replace_null(std::vector<int*>& v, int* p) { std::replace(v.begin(), v.end(), static_cast<int*>(nullptr), p); }

// The elements still borrow what the value points to.
// rules: STN-117
// expect: not-stone: loans: may store a loan of 'x'
void ranges_fill_local_address(std::vector<int*>& v) {
  int x = 0;
  std::ranges::fill(v, &x);
}

// rules: STN-117
// expect: not-stone: loans: changes 'w' while 'v' holds a loan of 'w[*]'
void fill_then_grow(std::vector<int*>& v, std::vector<int>& w) {
  int* q = w.data();
  std::ranges::fill(v, q);
  w.push_back(1);
}
