// pork-args: --silver --no-warnings
// std-trust: builtin
// SLV-214: a lambda that only adds its two parameters is std::plus in
// std::reduce; SLV-171: an operation whose laws are not shown is a limit
// of the proof, not an error.
#include <cassert>
#include <numeric>
#include <vector>

// rules: SLV-214, SLV-171
// expect: silver: assuming
bool squares() {
  std::vector<int> c{1, 4, 9, 16};
  const int r = std::reduce(c.begin(), c.end(), 0, [](int x, int y) { return x + y; });
  assert(r == 30);
  return true;
}

// rules: SLV-214, SLV-171
// expect: wrong_total: stone: not silver (error): assertion 'r == 31'
bool wrong_total() {
  std::vector<int> c{1, 4, 9, 16};
  const int r = std::reduce(c.begin(), c.end(), 0, [](const int& x, const int& y) { return y + x; });
  assert(r == 31);
  return true;
}

// rules: SLV-214, SLV-171
// expect: grouping_overflows: stone: not silver (error): arithmetic overflow in 'std::reduce': a grouping of the terms the standard allows ([numerics.defns]) overflows
bool grouping_overflows() {
  std::vector<int> c{2147483647, 1};
  const int r = std::reduce(c.begin(), c.end(), 0, [](int x, int y) { return x + y; });
  return r > 0;
}

// x + x is not commutative: the result is open, not an error.
// rules: SLV-171
// expect: doubled_left: stone: not silver (not supported): the operation of 'std::reduce' is not shown commutative and associative for all values
bool doubled_left() {
  std::vector<int> c{1, 2};
  const int r = std::reduce(c.begin(), c.end(), 0, [](int x, int y) { return x + x; });
  return r > 0;
}

// rules: SLV-214, SLV-171
// expect: silver: assuming std::reduce, std::vector size <= 16
long bounded_total(const std::vector<long>& c) {
  if (c.size() > 3) return 0;
  for (long v : c)
    if (v < -1000 || v > 1000) return 0;
  return std::reduce(c.begin(), c.end(), 0L, [](long x, long y) { return x + y; });
}
