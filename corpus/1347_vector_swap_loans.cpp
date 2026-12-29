// std-trust: builtin
#include <iterator>
#include <pork/annotations.hpp>
#include <memory_resource>
#include <vector>

using Numbers = std::vector<int>;

// rules: STN-95
// expect: stone: assuming
int both(int x, int y) {
  Numbers left{x, 2}, right{y, 4};
  auto i = std::next(left.begin());
  auto j = right.begin();
  int& a = left.front();
  const int& b = right.back();
  left.swap(right);
  return *i ^ *j ^ a ^ b;
}

// rules: STN-95
// expect: stone: assuming
int old_owner(int x) {
  Numbers a{x}, b{9};
  auto pos = a.begin();
  a.swap(b);
  a.clear();
  return *pos;
}

// rules: STN-95
// expect: not-stone: changes 'b'
int new_owner(int x) {
  Numbers a{x}, b{9};
  auto pos = a.begin();
  a.swap(b);
  b.clear();
  return *pos;
}

// rules: STN-95
// expect: not-stone: changes 'a'
int other_owner() {
  Numbers a{4}, b{5};
  int& item = b.front();
  a.swap(b);
  a.push_back(1);
  return item;
}

// rules: STN-95
// expect: not-stone: borrows 'b[*]', which goes out of scope
int shorter_lifetime() {
  Numbers a{1};
  auto pos = a.begin();
  {
    Numbers b{2};
    a.swap(b);
  }
  return *pos;
}

// rules: STN-95
// expect: not-stone
bool old_end() {
  Numbers a{1}, b{2};
  auto pos = a.end();
  a.swap(b);
  return pos == b.end();
}

// rules: STN-95
// expect: not-stone
bool advanced() {
  Numbers a{1}, b{2};
  auto pos = a.begin();
  ++pos;
  a.swap(b);
  return pos == b.end();
}

// rules: STN-95
// expect: not-stone
bool past() {
  Numbers a{1}, b{2};
  auto pos = std::next(a.begin());
  a.swap(b);
  return pos == b.end();
}

// rules: STN-95
// expect: not-stone
bool empty() {
  Numbers a, b{2};
  auto pos = a.begin();
  a.swap(b);
  return pos == b.end();
}

// rules: STN-95
// expect: not-stone
int same() {
  Numbers a{1};
  auto pos = a.begin();
  a.swap(a);
  return *pos;
}

// rules: STN-95
// expect: not-stone
int different_resources() {
  std::pmr::monotonic_buffer_resource one, two;
  std::pmr::vector<int> a({2, 4}, &one), b({3, 5}, &two);
  auto i = a.begin();
  a.swap(b);
  return *i;
}

// rules: STN-95
// expect: not-stone
int maybe_end() {
  Numbers a{1, 2}, b{3};
  auto i = a.begin();
  i = a.end();
  a.swap(b);
  return *i;
}

// rules: STN-95
// expect: not-stone
int one_past() {
  Numbers a{1, 2}, b{3};
  auto i = std::next(a.begin(), 2);
  a.swap(b);
  return *i;
}

// rules: STN-95
// expect: stone: assuming
int exchanged(int x) {
  Numbers a{x}, b{3};
  const int& r = a.front();
  a.swap(b);
  return r;
}

// rules: BRZ-3, STN-95
// expect: stone: not bronze: flow not computed: vector swap with a saved element
// expect-violation
int contract(int x) {
  PORK_DEPENDS_RESULT(x);
  Numbers a{4, 2, x}, b{3};
  auto i = std::next(a.begin(), 2);
  a.swap(b);
  return *i;
}
