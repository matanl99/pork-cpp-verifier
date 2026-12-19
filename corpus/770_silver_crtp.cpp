// pork-args: --silver
//
// SLV-164, STN-7: a member function of a CRTP base that casts *this to the
// derived class runs on the derived object itself.

#include <pork/annotations.hpp>

template <typename D>
struct Shape {
  // rules: SLV-164, STN-7
  // expect: stone: not silver: arithmetic overflow on signed * in self.side * self.side
  // expect[esbmc]: stone: not silver: arithmetic overflow on signed *
  int area() const { return static_cast<const D&>(*this).area_impl(); }
  // rules: SLV-164, STN-7
  // expect: stone: not silver: precondition of 'Square::grow_impl'
  void grow() { static_cast<D*>(this)->grow_impl(); }
};

struct Square : Shape<Square> {
  int side;
  // rules: SLV-164
  // expect: silver
  explicit Square(int s) : side(s) {}
  // rules: SLV-164
  // expect: stone: not silver: arithmetic overflow
  int area_impl() const { return side * side; }
  // rules: SLV-164
  // expect: silver
  void grow_impl() {
    PORK_PRE(side < 100);
    side = side + 1;
  }
};

// rules: SLV-164
// expect: silver
int expect_value(int x, int wanted) {
  PORK_PRE(x == wanted);
  return x;
}

// rules: SLV-164, STN-7
// expect: silver: assuming every Shape<Square> is a Square (CRTP)
int grown_area() {
  Square s{3};
  s.grow();
  return expect_value(s.area(), 16);
}

// rules: SLV-164, STN-7
// expect: stone: not silver: precondition of 'expect_value'
int growth_missed() {
  Square s{3};
  s.grow();
  return expect_value(s.area(), 9);
}

// rules: SLV-164, STN-7
// expect: stone: not silver: cannot translate to C: call of Shape<Square>::area on an object that is not seen to be a Square
int through_base(const Shape<Square>& shape) { return shape.area(); }
