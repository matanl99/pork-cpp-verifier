// pork-args: --silver
//
// SLV-190: a std::unique_ptr to a polymorphic class that is not final may
// own an object of any derived class. A dispatching call through it checks
// that it owns one and uses the interface contract; any other access to
// the object is not translated yet.

// std-trust: builtin
#include <memory>
#include <utility>
#include <pork/annotations.hpp>

struct Shape {
  // rules: STN-50
  // expect: silver
  virtual ~Shape() = default;
  virtual int area(int scale) const = 0;
  virtual void grow() = 0;
  int sides = 0;
  // rules: SLV-2
  // expect: stone: not silver: division by zero
  int per_side() const { return 12 / sides; }
};

#pragma clang diagnostic ignored "-Wreturn-type"
// rules: STN-56
// expect: stone
PORK_INTERFACE_CONTRACT int area(const Shape& self, int scale) {
  PORK_PRE(scale > 0 && scale < 100);
  PORK_POST(int r, r >= 0);
}
// rules: STN-56
// expect: stone
PORK_INTERFACE_CONTRACT void grow(Shape& self) {}

struct Square final : Shape {
  int side = 1;
  // rules: SLV-38
  // expect: silver
  int area(int scale) const override { return scale; }
  // rules: SLV-38
  // expect: silver
  void grow() override { side = 2; }
};

// rules: SLV-190, SLV-37
// expect: silver: assuming dispatch Shape::area
int made_here() {
  std::unique_ptr<Shape> s = std::make_unique<Square>();
  return s->area(3);
}

// rules: SLV-190, SLV-37
// expect: silver: assuming dispatch Shape::area
int through_star() {
  std::unique_ptr<Shape> s = std::make_unique<Square>();
  return (*s).area(3);
}

// The interface contract's precondition is checked at the call. The owner
// is known to own a Square, so the call is Square::area, which inherits
// the contract's precondition (SLV-38).
// rules: SLV-190, SLV-37
// expect: stone: not silver (error): precondition of the contract of 'Shape::area'
int scale_zero() {
  std::unique_ptr<Shape> s = std::make_unique<Square>();
  return s->area(0);
}

// rules: SLV-190
// expect: silver: assuming dispatch Shape::area
int tested(std::unique_ptr<Shape> s) {
  if (!s) return 0;
  s->grow();
  return s->area(2);
}

// An owner the function borrows may be empty.
// rules: SLV-190
// expect: stone: not silver: precondition of 'std::unique_ptr::operator->': get() != nullptr
int borrowed(const std::unique_ptr<Shape>& s) { return s->area(2); }

// rules: SLV-190
// expect: silver: assuming dispatch Shape::~Shape
void replaced(std::unique_ptr<Shape>& s) { s = std::make_unique<Square>(); }

// rules: SLV-190
// expect: silver: assuming dispatch Shape::~Shape
std::unique_ptr<Shape> made() { return std::make_unique<Square>(); }

// rules: SLV-190
// expect: silver: assuming dispatch Shape::area
int moved_on() {
  std::unique_ptr<Shape> s = std::make_unique<Square>();
  std::unique_ptr<Shape> t = std::move(s);
  s.reset();
  return t ? t->area(1) : 0;
}

// rules: SLV-190
// expect: stone: not silver: Silver does not handle std::unique_ptr::operator-> of a std::unique_ptr to a polymorphic type, other than for a dispatching call yet
int not_dispatching() {
  std::unique_ptr<Shape> s = std::make_unique<Square>();
  return s->per_side();
}

// rules: SLV-190
// expect: stone: not silver: Silver does not handle member of an object owned by a std::unique_ptr to a polymorphic type yet
int a_member() {
  std::unique_ptr<Shape> s = std::make_unique<Square>();
  return s->sides;
}

// A std::unique_ptr to a final class owns exactly that class.
// rules: SLV-190, SLV-77
// expect: silver: assuming dispatch Square::~Square
int final_owner() {
  std::unique_ptr<Square> s = std::make_unique<Square>();
  s->grow();
  return s->side;
}
