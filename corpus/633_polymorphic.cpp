// STN-197: std::polymorphic<T> (C++26) is a trusted value type for a value
// type T or a polymorphic base T, an owner in the loan model like
// std::indirect. Its object is made where it is constructed, of T or of a
// class derived from T, which shall be a polymorphic value.
// std: c++26
// std-trust: builtin
#include <memory>
#include <utility>
#include <vector>

struct Shape {
  // rules: STN-68
  // expect: stone
  virtual ~Shape() = default;
  virtual int area() const = 0;
  virtual void grow(int k) = 0;
};

struct Square final : Shape {
  int side = 1;
  // rules: STN-197
  // expect: stone
  int area() const override { return side * side; }
  // rules: STN-197
  // expect: stone
  void grow(int k) override { side += k; }
};

struct Point {
  int x = 0;
  int y = 0;
};

struct Point3 : Point {
  int z = 0;
};

// rules: STN-197
// expect: stone: assuming
int area_of(const std::polymorphic<Shape>& p) { return p->area(); }

// rules: STN-197
// expect: stone: assuming
void grow(std::polymorphic<Shape>& p) { p->grow(1); }

// rules: STN-197
// expect: stone: assuming
std::polymorphic<Shape> square() { return std::polymorphic<Shape>(std::in_place_type<Square>); }

// rules: STN-197
// expect: stone: assuming
std::polymorphic<Point> point3() { return std::polymorphic<Point>(std::in_place_type<Point3>); }

// A copy owns an object of its own.
// rules: STN-197
// expect: stone: assuming
int deep_copy(const std::polymorphic<Point>& p) {
  std::polymorphic<Point> q = p;
  q->x = 5;
  return p->x + q->x;
}

// rules: STN-197, STN-89
// expect: not-stone: loans: dereferences 'p', which may be empty
int moved_from(std::polymorphic<Shape> p) {
  std::polymorphic<Shape> q = std::move(p);
  return p->area();
}

// rules: STN-197, STN-89
// expect: stone: assuming
int checked(std::polymorphic<Point> p) {
  std::polymorphic<Point> q = std::move(p);
  // analyzer: cplusplus.Move: valueless_after_move() is the query for a moved-from polymorphic ([polymorphic.obs])
  if (p.valueless_after_move()) return q->x;
  return p->x;
}

// rules: STN-197, STN-62
// expect: not-stone: loans: changes 'p' while 'r' borrows 'p[*].x' and is used later
int loan_then_swap() {
  std::polymorphic<Point> p;
  std::polymorphic<Point> q;
  int& r = p->x;
  p.swap(q);
  return r;
}

// rules: STN-197
// expect: stone: assuming
int in_vector() {
  std::vector<std::polymorphic<Point>> v;
  v.emplace_back(std::in_place_type<Point3>);
  return v[0]->x;
}
