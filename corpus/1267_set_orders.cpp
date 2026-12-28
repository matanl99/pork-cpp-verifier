// std-trust: builtin
// pork-args: --silver
#include <algorithm>
#include <cassert>
#include <functional>
#include <iterator>
#include <vector>

struct Seat {
  int section;
  int row;
  // rules: SLV-95
  // expect: silver
  bool operator<(const Seat& b) const { return section < b.section; }
};

// rules: SLV-95
// expect: silver: assuming
void equal_runs() {
  const std::vector<Seat> a{{2, 1}, {2, 2}}, b{{2, 3}, {2, 4}, {2, 5}};
  std::vector<Seat> d;
  std::set_union(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(d));
  assert(d.size() == 3 && d[0].row == 1 && d[1].row == 2 && d[2].row == 5);
}

// rules: SLV-95
// expect: silver: assuming
void longer_left() {
  const std::vector<Seat> a{{2, 1}, {2, 2}}, b{{2, 3}};
  std::vector<Seat> d;
  std::set_difference(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(d));
  std::set_intersection(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(d));
  assert(d.size() == 2 && d[0].row == 2 && d[1].row == 1);
}

// rules: SLV-95
// expect: silver: assuming
void longer_right() {
  const std::vector<Seat> a{{2, 7}}, b{{2, 3}, {2, 4}};
  std::vector<Seat> d;
  std::set_symmetric_difference(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(d),
                               [](const Seat& x, const Seat& y) { return x.section < y.section; });
  assert(d.size() == 1 && d[0].row == 4);
}

// rules: SLV-95
// expect: silver: assuming
void descending() {
  const std::vector<int> a{9, 8, 8, 3}, b{8, 5, 3};
  std::vector<int> d(5);
  auto r = std::set_union(a.begin(), a.end(), b.begin(), b.end(), d.begin(), std::greater<>{});
  assert(r == d.end() && d[0] == 9 && d[2] == 8 && d[3] == 5 && d[4] == 3);
  assert(!std::includes(a.begin(), a.end(), b.begin(), b.end(), std::greater<>{}));
}

// rules: SLV-95
// expect: silver: assuming
void whole() {
  const std::vector<int> a{1, 1, 3}, b{1, 3};
  std::vector<int> d(1);
  std::ranges::set_symmetric_difference(a, b, d.begin());
  bool yes = std::ranges::includes(a, b);
  assert(yes && d[0] == 1);
}

// rules: SLV-95
// expect: stone: not silver: precondition
void reversed() {
  const std::vector<int> a{1, 2}, b;
  std::vector<int> d(2);
  std::ranges::set_union(a, b, d.begin(), std::greater<>{});
}

// rules: SLV-95
// expect: stone: not silver: precondition
void short_output() {
  const std::vector<int> a{4, 3}, b{4, 2};
  std::vector<int> d(1);
  std::set_symmetric_difference(a.begin(), a.end(), b.begin(), b.end(), d.begin(), std::greater<>{});
}

// rules: STN-177
// expect: not-stone: not a strict weak ordering
void reflexive() {
  const std::vector<int> a{1}, b{2};
  std::vector<int> d(2);
  std::set_union(a.begin(), a.end(), b.begin(), b.end(), d.begin(), [](int x, int y) { return x <= y; });
}
