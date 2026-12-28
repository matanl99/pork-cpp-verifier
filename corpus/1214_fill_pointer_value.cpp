// std-trust: builtin
#include <algorithm>
#include <span>
#include <vector>

// STN-117: when the elements are pointers, a pointer of that type given to
// std::fill or std::fill_n is the value written, not an iterator: the
// elements then borrow what it points to.

// rules: STN-117
// expect: not-stone: loans: may store a loan of 'x'
void fill_vector_address(std::vector<int*>& v) {
  int x = 0;
  std::fill(v.begin(), v.end(), &x);
}

// rules: STN-117
// expect: not-stone: loans: may store a loan of 'x'
void fill_vector_pointer(std::vector<int*>& v) {
  int x = 0;
  int* p = &x;
  std::fill(v.begin(), v.end(), p);
}

// rules: STN-117
// expect: not-stone: loans: may store a loan of 'x'
void fill_span_address(std::span<int*> s) {
  int x = 0;
  std::fill(s.begin(), s.end(), &x);
}

// rules: STN-117
// expect: not-stone: loans: may store a loan of 'x'
void fill_n_span_pointer(std::span<int*> s) {
  int x = 0;
  int* p = &x;
  std::fill_n(s.begin(), 1, p);
}

// Copying pointers from one range to another: what they point to, not the
// source range.
// rules: STN-117
// expect: stone: assuming
void copy_pointers(const std::vector<int*>& from, std::vector<int*>& to) {
  if (to.size() >= from.size()) std::copy(from.begin(), from.end(), to.begin());
}
