// std-trust: builtin
// STN-20, STN-21: a position made from an accessor's result that
// initializes a local is stored, not written through, in its expression.
#include <algorithm>
#include <iterator>
#include <vector>

// rules: STN-20, STN-21
// expect: stone: assuming
int from_reverse_end() {
  int a[]{0, 1, 2, 3};
  std::reverse_iterator<int*> x{std::rend(a) - std::size(a)};
  return *x;
}

// rules: STN-20, STN-21
// expect: stone: assuming
int from_reverse_end_assigned() {
  int a[]{0, 1, 2, 3};
  auto x = std::rend(a) - std::size(a);
  return *x;
}

// rules: STN-20, STN-21
// expect: stone: assuming
int last_by_step(std::vector<int>& v) {
  auto it = v.begin() + static_cast<long>(v.size()) - 1;
  return *it;
}

// rules: STN-20, STN-21
// expect: stone: assuming
int last_by_next() {
  int a[]{0, 1, 2, 3};
  auto x = std::next(std::rbegin(a), static_cast<long>(std::size(a)) - 1);
  return *x;
}

// A write in the same initializer stays a side effect.
// rules: STN-20, STN-21
// expect: not-stone
int grows_while_stepping(std::vector<int>& v) {
  auto it = v.begin() + (v.push_back(1), 0);
  return *it;
}

// rules: STN-20, STN-21
// expect: not-stone
long fills_while_reading(std::vector<int>& v) {
  auto n = std::fill_n(v.begin() + 1, 1, 7) - v.begin() + v[1];
  return n;
}

// rules: STN-20, STN-21
// expect: not-stone
int writes_through_position() {
  int a[]{0, 1, 2, 3};
  auto x = (*(std::begin(a) + 1) = 5) + a[1];
  return x;
}
