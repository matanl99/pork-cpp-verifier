#include "point.hpp"
int good() {
  Owner a(Point{3, 4});
  return by_ref(a);
}
int returned() {
  Owner a = make_point(7);
  return a.read().x;
}
int empty() {
  Owner a;
  return by_ref(a);
}
int direct() { return consume(Owner(Point{5, 6})); }
int empty_direct() { return consume(Owner()); }
int returned_empty() {
  Owner a = make_empty();
  return a.read().x;
}
int local_move() {
  Owner a(Point{1, 2});
  Owner b(std::move(a));
  return by_ref(b);
}
int main() { return good() + direct() + returned() == 15 ? 0 : 1; }
int after() {
  Owner a(Point{1, 2});
  Owner b(std::move(a));
  return by_ref(a);
}
