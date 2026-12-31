// pork-args: --silver
//
// SLV-234: a range-for over a temporary of a forwarding class evaluates it
// once and goes over the field of the begin() and end() its call selects.

// std-trust: builtin
#include <array>
#include <vector>

// The const overloads forward to `low`, the others to `high`. A temporary
// bound to the loop's range variable is not const.
struct Pair {
  std::array<int, 3> low;
  std::array<int, 3> high;
  // rules: SLV-234
  // expect: stone: not silver (not supported yet): Silver does not handle
  auto begin() const { return low.begin(); }
  // rules: SLV-234
  // expect: stone: not silver (not supported yet): Silver does not handle
  auto end() const { return low.end(); }
  // rules: SLV-234
  // expect: stone: not silver (not supported yet): Silver does not handle
  auto begin() { return high.begin(); }
  // rules: SLV-234
  // expect: stone: not silver (not supported yet): Silver does not handle
  auto end() { return high.end(); }
};

// rules: SLV-234
// expect: silver: assuming
Pair sample() { return Pair{{1, 2, 3}, {4, 5, 6}}; }

// rules: SLV-234
// expect: silver: assuming
int last_digits() {
  int n = 0;
  for (int x : sample()) n += x % 10;
  return n;
}

// The loop sums `high`: 4 + 5 + 6 = 15, so the divisor is zero.
// rules: SLV-234
// expect: stone: not silver (error): division by zero
int off_fifteen() {
  int n = 0;
  for (int x : sample()) n += x;
  return 100 / (n - 15);
}

struct Box {
  std::vector<int> items;
  // rules: SLV-234
  // expect: stone: not silver (not supported yet): Silver does not handle
  auto begin() const { return items.begin(); }
  // rules: SLV-234
  // expect: stone: not silver (not supported yet): Silver does not handle
  auto end() const { return items.end(); }
};

// rules: SLV-234
// expect: silver: assuming
Box filled(int a) {
  Box b;
  if (a > 0 && a < 100) b.items.push_back(a);
  return b;
}

// rules: SLV-234
// expect: silver: assuming
int total(int a) {
  int s = 0;
  for (int x : filled(a)) s += x;
  return s;
}

// The element is a; 0 when the box is empty.
// rules: SLV-234
// expect: stone: not silver (error): division by zero
int per_total(int a) {
  int s = 0;
  for (int x : filled(a)) s += x;
  return 100 / s;
}
