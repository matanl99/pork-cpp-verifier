// STN-214: the operator== that a defaulted operator<=> declares is checked
// as `bool operator==(const T&) const = default;` written out.

#include <compare>

struct Point {
  int x;
  int y;
  // rules: STN-214
  // expect: stone
  // expect: stone
  auto operator<=>(const Point&) const = default;
};

// rules: STN-214
// expect: stone
bool same_point(Point a, Point b) { return a == b; }

// rules: STN-214
// expect: stone
bool other_point(Point a, Point b) { return a != b; }

struct Segment {
  Point from;
  Point to;
  // rules: STN-214
  // expect: stone
  auto operator<=>(const Segment&) const = default;
};

// rules: STN-214
// expect: stone
bool same_segment(const Segment& a, const Segment& b) { return a == b; }

struct Cell {
  int row;
  // rules: STN-214
  // expect: stone
  friend auto operator<=>(const Cell&, const Cell&) = default;
};

// rules: STN-214
// expect: stone
bool same_cell(Cell a, Cell b) { return a == b; }

int compared = 0;

struct Counted {
  int v;
  // rules: STN-214
  // expect: not-stone: uses variable 'compared' with static storage
  bool operator==(const Counted& o) const {
    ++compared;
    return v == o.v;
  }
  // rules: STN-214
  // expect: stone
  auto operator<=>(const Counted& o) const { return v <=> o.v; }
};

struct Holder {
  Counted c;
  // rules: STN-214
  // expect: not-stone: calls non-stone 'Counted::operator=='
  auto operator<=>(const Holder&) const = default;
};

// rules: STN-214
// expect: not-stone: calls non-stone 'Holder::operator=='
bool same_holder(Holder a, Holder b) { return a == b; }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"same_point", [] { return same_point({1, 2}, {1, 2}) && other_point({1, 2}, {2, 1}) ? 0 : 1; }},
               {"same_segment", [] { return same_segment({{0, 0}, {1, 1}}, {{0, 0}, {1, 1}}) ? 0 : 1; }},
               {"same_cell", [] { return !same_cell({1}, {2}) ? 0 : 1; }})
#endif
