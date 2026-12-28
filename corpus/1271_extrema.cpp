// std-trust: builtin
// pork-args: --silver
#include <algorithm>
#include <cassert>
#include <compare>
#include <functional>
#include <vector>

// rules: SLV-110
// expect: silver
bool later(const int& a, const int& b) { return a > b; }

struct Slot {
  int time;
  int lane;
  // rules: SLV-60
  // expect: silver: assuming
  friend auto operator<=>(const Slot& a, const Slot& b) { return a.time <=> b.time; }
  // rules: SLV-1
  // expect: silver
  friend bool operator==(const Slot& a, const Slot& b) { return a.time == b.time; }
};

// rules: SLV-95
// expect: silver: assuming
void equal_keys() {
  const Slot a{3, 5}, b{3, 9};
  int x = std::min(a, b).lane;
  int y = std::ranges::max(a, b).lane;
  assert(x == 5 && y == 5);
}

// rules: SLV-95
// expect: silver: assuming
void pair_ties() {
  const Slot a{3, 5}, b{3, 9};
  const auto p = std::minmax(a, b);
  const auto q = std::ranges::minmax(a, b);
  assert(p.first.lane == 5 && p.second.lane == 9);
  assert(q.min.lane == 5 && q.max.lane == 9);
}

// rules: SLV-95
// expect: silver: assuming
void choose() {
  const int a = 1, b = 3;
  auto x = std::min(a, b, [](int l, int r) { return l > r; });
  auto y = std::max(a, b, later);
  auto z = std::ranges::min(a, b, std::greater<>{});
  assert(x == 3 && y == 1 && z == 3);
}

// rules: SLV-95
// expect: silver: assuming
void list_ties() {
  const Slot a{3, 1}, b{0, 3}, c{3, 8};
  auto x = std::max({a, b, c});
  auto r = std::minmax({a, b, c});
  assert(x.lane == 1 && r.first.lane == 3 && r.second.lane == 8);
}

// rules: SLV-95
// expect: silver: assuming
void range() {
  std::vector<int> scores{4, 1, 7};
  auto m = std::ranges::min(scores);
  auto r = std::ranges::minmax(scores);
  assert(m == 1 && r.min == 1 && r.max == 7);
}

// rules: SLV-95
// expect: silver: assuming
void tied_clamp() {
  const Slot x{2, 1}, lo{2, 9}, hi{4, 3};
  int lane = std::ranges::clamp(x, lo, hi).lane;
  assert(lane == 1);
}

// rules: SLV-95
// expect: stone: not silver: precondition
int reversed() {
  return std::clamp(2, 1, 4, std::greater<>{});
}

// rules: SLV-95
// expect: stone: not silver: assertion
void wrong() {
  const int a = 4, b = 1;
  int x = std::ranges::max(a, b, std::less<>{});
  assert(x == 1);
}

// rules: SLV-95
// expect: silver: assuming
void observe_updates() {
  int a = 7, b = 4;
  auto r = std::minmax(a, b);
  b = 9;
  assert(r.first == 9 && r.second == 7);
}

// rules: SLV-95
// expect: stone: not silver: precondition
int empty() {
  std::vector<int> v;
  return std::ranges::min(v);
}
