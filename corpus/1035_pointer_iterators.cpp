// std-trust: builtin
#include <algorithm>
#include <array>
#include <iterator>

// rules: STN-21, STN-157
// expect: stone: assuming
void copy_left(std::array<int, 3>& a) {
  std::copy(std::next(a.begin()), a.end(), a.begin());
}

// rules: STN-21, STN-157
// expect: stone: assuming
void move_left(std::array<int, 3>& a) {
  std::move(std::next(a.begin()), a.end(), a.begin());
}

// rules: STN-21, STN-157
// expect: stone: assuming
void copy_right(std::array<int, 3>& a) {
  std::copy_backward(a.begin(), std::prev(a.end()), a.end());
}

// rules: STN-21, STN-157
// expect: stone: assuming
void move_right(std::array<int, 3>& a) {
  std::move_backward(a.begin(), std::prev(a.end()), a.end());
}

// rules: STN-21
// expect: stone: assuming
int count() {
  int a[3] = {1, 2, 3};
  return std::distance(std::begin(a), std::end(a)) + 1;
}

// rules: STN-21
// expect: not-stone: side effect inside expression
int fill(int* p) { return *std::fill_n(p, 1, 0); }

// rules: STN-21
// expect: stone: requires non-null
int* next(int* p) { *p = 1; return p; }

// rules: STN-21
// expect: not-stone: side effect inside expression
int user_function(int* p) { return *next(p); }

// rules: STN-21, STN-157
// expect: stone: assuming
int raw_left() {
  int a[3] = {1, 2, 3};
  std::copy(std::next(std::begin(a)), std::end(a), std::begin(a));
  return a[0];
}

// rules: STN-21, STN-77
// expect: not-stone: loans: the range (first, last)
void wrong_range(std::array<int, 3>& a, std::array<int, 3>& b) {
  std::copy(std::next(a.begin()), b.end(), a.begin());
}

// rules: STN-21, STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int unguarded(int* p) { return *std::next(p); }
