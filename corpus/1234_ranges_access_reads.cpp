// std-trust: builtin
#include <algorithm>
#include <cassert>
#include <ranges>
#include <vector>

// STN-21, STN-78: std::ranges::begin(c) and std::ranges::end(c) (also
// cbegin, cend) of a std container or a built-in array return c.begin() /
// c.end() ([range.access.begin], [range.access.end]) and change nothing,
// as `c.end()`: inside an assert they read c. A class of the program keeps
// its own begin(), which is a call of its own.

// rules: STN-21, STN-78
// expect: stone: assuming
bool min_element_not_at_end() {
  std::vector<int> c{1, 2};
  auto r = std::ranges::min_element(c);
  assert(r != std::ranges::end(c));
  return true;
}

// rules: STN-21, STN-78
// expect: stone: assuming
bool begin_not_end() {
  std::vector<int> c{1, 2};
  assert(std::ranges::begin(c) != std::ranges::end(c));
  assert(std::ranges::cbegin(c) != std::ranges::cend(c));
  return true;
}

// rules: STN-21, STN-78
// expect: stone: assuming
bool array_begin_not_end() {
  int a[2] = {1, 2};
  assert(std::ranges::begin(a) != std::ranges::end(a));
  return true;
}

// The position still borrows c.
// rules: STN-62
// expect: not-stone: loans: changes 'c' while 'it' borrows 'c[*]'
int begin_then_push() {
  std::vector<int> c{1, 2};
  auto it = std::ranges::begin(c);
  c.push_back(3);
  return *it;
}

struct Bag {
  std::vector<int> v{1, 2};
  // rules: STN-21
  // expect: stone: assuming
  std::vector<int>::iterator begin() { return v.begin(); }
  // rules: STN-21
  // expect: stone: assuming
  std::vector<int>::iterator end() { return v.end(); }
};

// rules: STN-21
// expect: not-stone: side effect inside expression: call to 'std::ranges::__access::_End::operator()<Bag &>' modifies its arguments
bool own_class_in_assert() {
  Bag b;
  assert(std::ranges::end(b) != b.v.begin());
  return true;
}
