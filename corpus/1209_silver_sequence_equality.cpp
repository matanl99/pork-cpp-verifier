// pork-args: --silver --no-warnings
// std-trust: builtin
// SLV-207: == and != of two sequences: the same size and equal elements in
// order.
#include <cassert>
#include <deque>
#include <list>
#include <string>
#include <utility>
#include <vector>

// rules: SLV-207
// expect: silver: assuming
bool after_push() {
  std::vector<int> c{1, 2, 3};
  c.push_back(4);
  assert(c == (std::vector<int>{1, 2, 3, 4}));
  return true;
}

// rules: SLV-207
// expect: wrong_contents: stone: not silver (error): assertion
bool wrong_contents() {
  std::vector<int> c{1, 2, 3};
  assert(c == (std::vector<int>{1, 2, 4}));
  return true;
}

// rules: SLV-207
// expect: silver: assuming
bool strings() {
  std::vector<std::string> c{"to", "be"};
  assert(c == (std::vector<std::string>{"to", "be"}));
  return true;
}

// rules: SLV-207
// expect: silver: assuming
bool list_front() {
  std::list<int> c{1, 2};
  c.push_front(0);
  assert(c == (std::list<int>{0, 1, 2}));
  return true;
}

// rules: SLV-207
// expect: silver: assuming
bool deque_sizes_differ() {
  std::deque<int> c{1, 2};
  assert(c != (std::deque<int>{1, 2, 3}));
  return true;
}

// rules: SLV-207
// expect: silver: assuming
bool pairs() {
  std::vector<std::pair<int, int>> c{{1, 2}};
  assert(c == (std::vector<std::pair<int, int>>{{1, 2}}));
  return true;
}

// -0.0 == 0.0 for the elements, so for the vectors too.
// rules: SLV-207
// expect: silver: assuming
bool signed_zero() {
  std::vector<double> c{0.0};
  assert(c == (std::vector<double>{-0.0}));
  return true;
}

// rules: SLV-207
// expect: silver: assuming std::vector size <= 16
bool differs(const std::vector<int>& a, const std::vector<int>& b) {
  return a != b;
}
