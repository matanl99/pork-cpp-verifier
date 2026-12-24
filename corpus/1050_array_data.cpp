// std-trust: builtin
#include <array>
#include <iterator>

using A = std::array<int, 3>;

// rules: STN-191
// expect: stone: assuming
int raw() {
  int a[3] = {1, 2, 3};
  auto p = std::data(a);
  return *p;
}

// rules: STN-191
// expect: stone: assuming
int first(A& a) {
  auto p = std::data(a);
  return *p;
}

// rules: STN-191
// expect: stone: assuming
int read_const(const A& a) { return *std::data(a); }

// rules: STN-191
// expect: stone: assuming
int last(A& a) { return *(std::data(a) + 2); }

// rules: STN-191
// expect: not-stone: pointer arithmetic or ordering
int past(A& a) { return *(std::data(a) + 3); }

// rules: STN-112
// expect: stone: assuming
bool empty(std::array<int, 0>& a) { return std::data(a) == nullptr; }

// rules: STN-39
// expect: not-stone: the end position
int no_element(std::array<int, 0>& a) { return *std::data(a); }

// rules: STN-21, STN-191
// expect: stone: assuming
int count(A& a) { return std::distance(std::data(a), std::end(a)) + 1; }

// rules: STN-191
// expect: not-stone: loans: the range (first, last)
int wrong(A& a, A& b) { return std::distance(std::data(a), std::end(b)); }

// rules: STN-191
// expect: not-stone: loans: returns a loan
int* escape() {
  int a[2] = {};
  return std::data(a);
}

// rules: STN-191
// expect: not-stone: loans: 'p' borrows a temporary
int expired() {
  auto p = std::data(A{});
  return *p;
}

// rules: STN-20
// expect: stone: assuming
void change(A& a) { *std::data(a) = 2; }

// rules: STN-21
// expect: not-stone: side effect inside expression
int increment(A& a) { return (*std::data(a))++ + a[1]; }

// rules: STN-20
// expect: stone
void assign(int& x, int& y) { x = y; }

// rules: STN-20
// expect: not-stone: loans: operands
void overlap(A& a) { assign(*std::data(a), *std::data(a)); }

struct Custom {
  int n;
  int* data();
};

// rules: STN-20
// expect: not-stone: calls 'std::data<Custom>'
bool custom(Custom& c) { return std::data(c) == nullptr; }
