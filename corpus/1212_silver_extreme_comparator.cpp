// pork-args: --silver --no-warnings
// std-trust: builtin
// SLV-210: min_element and max_element with a comparator return the
// first of the equivalent extremes; the comparator's order is checked.
#include <algorithm>
#include <cassert>
#include <functional>
#include <vector>

struct Reading {
  int level;
  int stamp;
};

// rules: SLV-210, SLV-203
// expect: silver: assuming
bool reversed_order() {
  std::vector<int> c{3, 1, 3, 1};
  auto r = std::min_element(c.begin(), c.end(), [](int a, int b) { return a > b; });
  long d = r - c.begin();
  assert(*r == 3 && d == 0);
  return true;
}

// rules: SLV-210, SLV-203
// expect: later_equal: stone: not silver (error): assertion 'd == 2'
bool later_equal() {
  std::vector<int> c{3, 1, 3, 1};
  auto r = std::max_element(c.begin(), c.end(), [](int a, int b) { return a < b; });
  long d = r - c.begin();
  assert(d == 2);
  return true;
}

// rules: SLV-210, SLV-203
// expect: silver: assuming
bool by_member() {
  std::vector<Reading> c{{1, 9}, {2, 0}, {2, 5}};
  auto r = std::max_element(c.begin(), c.end(), [](const Reading& u, const Reading& v) { return u.level < v.level; });
  assert(r->stamp == 0);
  return true;
}

// rules: SLV-210, SLV-167
// expect: silver: assuming
bool greater_object() {
  std::vector<int> c{3, 1, 1};
  auto r = std::max_element(c.begin(), c.end(), std::greater<int>{});
  long d = r - c.begin();
  assert(d == 1);
  return true;
}

// rules: SLV-210, SLV-203
// expect: silver: assuming
bool empty_range() {
  std::vector<int> c;
  auto r = std::min_element(c.begin(), c.end(), [](int a, int b) { return a < b; });
  return r == c.end();
}

// a - b < 1 is a <= b on these values: not irreflexive.
// rules: SLV-210, SLV-203
// expect: not_strict: stone: not silver (error): precondition of 'std::min_element': the comparator is a strict weak ordering ([alg.sorting]): comp(x, x) is false
bool not_strict() {
  std::vector<int> c{3, 1, 2};
  auto r = std::min_element(c.begin(), c.end(), [](int a, int b) { return a - b < 1; });
  return *r == 1;
}

// rules: SLV-210, SLV-203
// expect: silver: assuming std::max_element, std::vector size <= 16
int largest(const std::vector<int>& c) {
  if (c.empty()) return 0;
  return *std::max_element(c.begin(), c.end(), [](int a, int b) { return a < b; });
}
