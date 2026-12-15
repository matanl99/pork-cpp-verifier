// pork-args: --silver
// std-trust: builtin
//
// SLV-41: Silver does not translate a function that returns `T&` or `T*`
// (not const) into a parameter yet, nor a caller of one: the caller writes
// through the result, and a C function returning the value would let the
// proof miss that write.

#include <array>
#include <cstddef>
#include <pork/annotations.hpp>
#include <vector>

struct Point {
  int x;
  int y;
};

// rules: SLV-41
// expect: stone: not silver (not supported): cannot translate to C: return type int & (a non-const reference, not translated yet)
int& first(std::vector<int>& v) {
  PORK_PRE(!v.empty());
  return v[0];
}

// rules: SLV-41
// expect: stone: not silver (not supported): cannot translate to C: return type int * (a writable pointer, not translated yet)
int* x_ptr(Point& p) { return &p.x; }

// The write through the result makes p.x 100, out of range for t.
// rules: SLV-41
// expect: stone: not silver: cannot translate 'x_ptr' to C
int index_after_write(Point& p) {
  PORK_PRE(p.x >= 0 && p.x < 10);
  const std::array<int, 10> t{};
  int* q = x_ptr(p);
  *q = 100;
  return t[static_cast<std::size_t>(p.x)];
}

// rules: SLV-41
// expect: stone: not silver: cannot translate 'first' to C
int index_after_assign(std::vector<int>& v) {
  PORK_PRE(!v.empty() && v[0] >= 0 && v[0] < 10);
  const std::array<int, 10> t{};
  first(v) = 100;
  return t[static_cast<std::size_t>(v[0])];
}
