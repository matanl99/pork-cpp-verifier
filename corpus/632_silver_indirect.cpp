// pork-args: --silver
//
// SLV-148: std::indirect<T> is translated like std::unique_ptr: `{has, v}`,
// where has is false when the object is valueless (after a move from it).
// `*p` and `p->` on a valueless one break their precondition, a finding.
// Every constructor other than a move makes the object, and a copy copies it.
// std: c++26
// std-trust: builtin
#include <memory>
#include <utility>

#include <pork/annotations.hpp>

struct Point {
  int x;
  int y;
};

struct Shape {
  std::indirect<int> corner;
};

// rules: SLV-148
// expect: silver: assuming
int checked(const std::indirect<int>& p) { return p.valueless_after_move() ? 0 : *p % 7; }

// A parameter may be valueless, as a std::unique_ptr may be empty.
// rules: SLV-148
// expect: stone: not silver: precondition of 'std::indirect::operator*': !valueless_after_move()
int unchecked(const std::indirect<int>& p) { return *p; }

// rules: SLV-148
// expect: silver: assuming
int with_pre(const std::indirect<Point>& p) {
  PORK_PRE(!p.valueless_after_move());
  return p->x / 2 + (*p).y % 3;
}

// rules: SLV-148
// expect: silver: assuming
int made() {
  std::indirect<int> a;
  std::indirect<int> b(7);
  std::indirect<Point> c(Point{1, 2});
  std::indirect<int> d(std::in_place, 5);
  return 100 / (*b + *a + c->y + *d);
}

// A copy owns an object of its own: writing it leaves the source as it was.
// rules: SLV-148
// expect: silver: assuming
int deep_copy() {
  std::indirect<int> p(3);
  std::indirect<int> q = p;
  *q = 0;
  return 10 / *p;
}

// rules: SLV-148
// expect: silver: assuming
int moved_maybe(bool take) {
  std::indirect<int> p(3);
  std::indirect<int> q(1);
  if (take) q = std::move(p);
  if (p.valueless_after_move()) return 10 / (*q - 2);
  return *p;
}

// rules: SLV-148
// expect: stone: not silver: division by zero
int moved_maybe_zero(bool take) {
  std::indirect<int> p(3);
  std::indirect<int> q(1);
  if (take) q = std::move(p);
  if (p.valueless_after_move()) return 10 / (*q - 3);
  return *p;
}

// rules: SLV-148
// expect: silver: assuming
int assigned(std::indirect<int> p) {
  std::indirect<int> q(4);
  p = q;
  *q = 0;
  return 8 / *p;
}

// rules: SLV-148
// expect: silver: assuming
int swapped() {
  std::indirect<int> p(1);
  std::indirect<int> q(0);
  p.swap(q);
  return 6 / *q;
}

// rules: SLV-148
// expect: silver: assuming
bool same(const std::indirect<int>& a, const std::indirect<int>& b) { return a == b; }

// rules: SLV-148
// expect: silver: assuming
int equal_after_move() {
  std::indirect<int> a(1);
  std::indirect<int> b(1);
  std::indirect<int> c = std::move(a);
  std::indirect<int> d = std::move(b);
  return (a == b && c == d && !(a != b)) ? 1 : 1 / (*c - *d);
}

// A default-constructed field owns a value-initialised object.
// rules: SLV-148
// expect: silver: assuming
int in_field() {
  Shape s;
  return 10 / (*s.corner + 1);
}
