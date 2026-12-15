// pork-args: --silver
// std-trust: builtin
//
// `auto& [a, b]` in a range-for names parts of the element (STN-35): a
// write through a binding is a write to the element, and the proof sees it
// (SLV-56).
#include <pork/annotations.hpp>
#include <utility>
#include <vector>

// rules: STN-35, SLV-56
// expect: stone: not silver: division by zero
int pairs_then_divide(std::vector<std::pair<int, int>>& v) {
  PORK_PRE(v.size() == 1);
  v[0] = {0, 5};
  for (auto& [a, b] : v) a = b;
  return 10 / (v[0].first - 5);
}

struct Point {
  int x;
  int y;
};

// rules: STN-35, SLV-56
// expect: stone: not silver: division by zero
int points_then_divide(std::vector<Point>& v) {
  PORK_PRE(v.size() == 1);
  v[0] = {1, 2};
  for (auto& [x, y] : v) x += y;
  return 10 / (v[0].x - 3);
}

// rules: STN-35, SLV-56
// expect: silver: std::vector size <= 16
int pairs_then_divide_safely(std::vector<std::pair<int, int>>& v) {
  PORK_PRE(v.size() == 1);
  v[0] = {0, 5};
  for (auto& [a, b] : v) a = b;
  return 10 / v[0].first;
}
