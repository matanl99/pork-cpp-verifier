#include "point.hpp"
int by_ref(const Owner &a) { return a.read().x; }
int consume(Owner a) { return a.read().x; }
Owner make_point(int x) { return Owner(Point{x, 1}); }
Owner make_empty() { return Owner(); }
int local_check(int x) {
  Owner a(Point{x, 1});
  Owner b(std::move(a));
  return b.read().x;
}
