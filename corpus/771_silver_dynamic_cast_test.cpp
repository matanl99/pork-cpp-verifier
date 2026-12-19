// pork-args: --silver
//
// SLV-165, STN-89: a dynamic_cast to a pointer that is only tested for null
// is the test; the proof does not follow the dynamic type.

#include <pork/annotations.hpp>

struct Animal {
  // rules: SLV-165
  // expect: silver
  virtual ~Animal() = default;
  // rules: SLV-165
  // expect: silver
  virtual int legs() const { return 4; }
};

struct Bird : Animal {
  // rules: SLV-165
  // expect: silver
  int legs() const override { return 2; }
};

// rules: SLV-165
// expect: silver
int expect_value(int x, int wanted) {
  PORK_PRE(x == wanted);
  return x;
}

// rules: SLV-165, STN-89
// expect: silver
int is_bird(const Animal& a) { return dynamic_cast<const Bird*>(&a) != nullptr ? 1 : 0; }

// rules: SLV-165, STN-89
// expect: silver
int not_bird(const Animal& a) {
  if (!dynamic_cast<const Bird*>(&a)) return 1;
  return 0;
}

// An animal may be a bird or not.
// rules: SLV-165, STN-89
// expect: stone: not silver: precondition of 'expect_value'
int assumed_bird(const Animal& a) { return expect_value(is_bird(a), 1); }

// A bird is always an animal.
// rules: SLV-165, STN-89
// expect: silver
int always_animal(const Bird& b) { return expect_value(dynamic_cast<const Animal*>(&b) == nullptr ? 0 : 1, 1); }

// rules: SLV-165, STN-89
// expect: stone: not silver: cannot translate to C: dynamic_cast used other than in a test for null
int legs_of_bird(const Animal& a) {
  if (const auto* b = dynamic_cast<const Bird*>(&a)) return b->legs();
  return 0;
}
