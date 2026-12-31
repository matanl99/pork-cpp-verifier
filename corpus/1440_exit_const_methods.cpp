// A declared exit on a const method or a static member function (SLV-244):
// the guard may read the receiver's integer fields; a non-const method,
// a guard reading another field and a class with a base stay outside.
#include <pork/annotations.hpp>
#include <stdexcept>

struct Counter {
  int limit;
  // rules: SLV-244
  // expect: stone: assuming throws std::out_of_range
  int take(int n) const {
    PORK_THROWS_IF(std::out_of_range, n > limit);
    PORK_POST(int r, r == n && r <= limit);
    if (n > limit) throw std::out_of_range("over");
    return n;
  }
  // rules: SLV-244
  // expect: stone: assuming throws std::invalid_argument
  static int half(int n) {
    PORK_THROWS_IF(std::invalid_argument, n < 0);
    if (n < 0) throw std::invalid_argument("negative");
    return n / 2;
  }
};

// rules: SLV-246
// expect: stone: assuming dispatch std::exception::~exception
int use(int n) {
  Counter c{3};
  try {
    return c.take(n);
  } catch (const std::out_of_range&) {
    return 0;
  }
}

struct Mutating {
  int limit;
  // rules: SLV-244
  // expect: not-stone: PORK_THROWS_IF requires a free function, a static member function or a const non-virtual method
  int take(int n) {
    PORK_THROWS_IF(std::out_of_range, n > limit);
    if (n > limit) throw std::out_of_range("over");
    return n;
  }
};

struct Scaled {
  double ratio;
  // rules: SLV-244
  // expect: not-stone: PORK_THROWS_IF requires a pure boolean guard over entry parameters, the receiver's fields and constants
  int take(int n) const {
    PORK_THROWS_IF(std::out_of_range, ratio > 0.5);
    if (ratio > 0.5) throw std::out_of_range("too large");
    return n;
  }
};

struct Base {
  int limit;
};

struct Derived : Base {
  // rules: SLV-244
  // expect: not-stone: PORK_THROWS_IF on a method requires a class without bases, templates, unions, bit-fields and mutable, volatile or reference fields
  int take(int n) const {
    PORK_THROWS_IF(std::out_of_range, n > limit);
    if (n > limit) throw std::out_of_range("over");
    return n;
  }
};
