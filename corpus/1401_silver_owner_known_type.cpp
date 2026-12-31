// pork-args: --silver
// SLV-190, SLV-34: a local std::unique_ptr<T> made by std::make_unique<D>
// and only called through and tested owns a D for as long as it lives. A
// dispatching call through it calls D's own function on that D, with no
// interface contract. Any other use of the owner keeps the contract.

// std-trust: builtin
#include <cassert>
#include <memory>
#include <utility>

struct Lamp {
  // rules: SLV-190
  // expect: silver
  virtual ~Lamp() = default;
  virtual int glow() const = 0;
  virtual void dim(int by) = 0;
};

struct Bulb : Lamp {
  int level = 8;
  // rules: SLV-34
  // expect: silver
  int glow() const override { return level; }
  // rules: SLV-34
  // expect: stone: not silver (error): arithmetic overflow on signed -
  void dim(int by) override { level -= by; }
};

// rules: SLV-190, SLV-34
// expect: silver: assuming dispatch Bulb::~Bulb, dispatch Lamp::glow, dispatch Lamp::~Lamp, std::make_unique
int bright() {
  std::unique_ptr<Lamp> p = std::make_unique<Bulb>();
  int g = p->glow();
  assert(g == 8);
  return g;
}

// The object changes through the owner: the same D.
// rules: SLV-190, SLV-34
// expect: silver: assuming dispatch Bulb::~Bulb, dispatch Lamp::dim, dispatch Lamp::glow, dispatch Lamp::~Lamp
int dimmed() {
  std::unique_ptr<Lamp> p = std::make_unique<Bulb>();
  p->dim(3);
  (*p).dim(1);
  int g = p->glow();
  assert(g == 4);
  return g;
}

// rules: SLV-190, SLV-34
// expect: stone: not silver (error): assertion 'g == 8'
int dimmed_wrong() {
  std::unique_ptr<Lamp> p = std::make_unique<Bulb>();
  p->dim(3);
  int g = p->glow();
  assert(g == 8);
  return g;
}

// D's function runs with D's state: a real overflow from the argument.
// rules: SLV-190, SLV-34
// expect: stone: not silver (error): arithmetic overflow on signed -
int dimmed_by(int by) {
  std::unique_ptr<Lamp> p = std::make_unique<Bulb>();
  p->dim(by);
  return p->glow();
}

// Tests of the owner keep the type known.
// rules: SLV-190, SLV-34
// expect: silver: assuming dispatch Bulb::~Bulb, dispatch Lamp::glow, dispatch Lamp::~Lamp, std::make_unique
int tested() {
  std::unique_ptr<Lamp> p = std::make_unique<Bulb>();
  // expect-warning: this statement is never reached (dead code)
  if (!p) return 0;
  return p->glow();
}

// --- The interface contract is still needed ---

struct Led : Lamp {
  // rules: SLV-34
  // expect: silver
  int glow() const override { return 1; }
  // rules: SLV-34
  // expect: silver
  void dim(int) override {}
};

// The owner may get another object.
// rules: SLV-190
// expect: stone: not silver (not supported): no contract for 'Lamp::glow (interface contract)'
int swapped(bool other) {
  std::unique_ptr<Lamp> p = std::make_unique<Bulb>();
  if (other) p = std::make_unique<Led>();
  return p->glow();
}

// The object moves to another owner.
// rules: SLV-190
// expect: stone: not silver (not supported): no contract for 'Lamp::glow (interface contract)'
int moved() {
  std::unique_ptr<Lamp> p = std::make_unique<Bulb>();
  std::unique_ptr<Lamp> q = std::move(p);
  return q->glow();
}

// The overrider is inherited from a base of D.
struct Spot : Bulb {};

// rules: SLV-190
// expect: stone: not silver (not supported): no contract for 'Lamp::glow (interface contract)'
int inherited_overrider() {
  std::unique_ptr<Lamp> p = std::make_unique<Spot>();
  return p->glow();
}
