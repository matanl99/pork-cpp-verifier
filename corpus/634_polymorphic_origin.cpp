// STN-197, STN-186: a std::polymorphic<Shape> made of a class that is no
// polymorphic value is rejected where it is made, and every function that
// receives a std::polymorphic<Shape> is not Stone: its object may be one.
// std: c++26
// std-trust: builtin
#include <memory>
#include <vector>

struct Shape {
  // rules: STN-68
  // expect: stone
  virtual ~Shape() = default;
  virtual int area() const = 0;
};

// Holds a pointer: no polymorphic value.
struct Pinned final : Shape {
  int* at = nullptr;
  // rules: STN-197
  // expect: stone
  int area() const override { return 0; }
};

// rules: STN-197, STN-186
// expect: not-stone: which makes it own a Pinned, not a polymorphic value
int area_of(const std::polymorphic<Shape>& p) { return p->area(); }

// rules: STN-197
// expect: not-stone: std::in_place_type<Pinned>: Pinned is not a polymorphic value
std::polymorphic<Shape> pinned() { return std::polymorphic<Shape>(std::in_place_type<Pinned>); }

// rules: STN-197
// expect: not-stone: std::in_place_type<Pinned>: Pinned is not a polymorphic value
void pinned_into(std::vector<std::polymorphic<Shape>>& v) { v.emplace_back(std::in_place_type<Pinned>); }
