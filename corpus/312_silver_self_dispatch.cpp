// pork-args: --silver
// SLV-18: en implementation som dispatchar till sin egen gränssnittsmetod
// bevisas inte med sitt eget kontrakt (granskning av Silver 2026-12-04, SA1).
#include <pork/annotations.hpp>

struct IClock {
  // rules: SLV-18
  // expect: silver
  virtual ~IClock() = default;
  virtual int now() const = 0;
};

#pragma clang diagnostic ignored "-Wreturn-type"
// rules: SLV-18
// expect: stone
PORK_INTERFACE_CONTRACT int now(const IClock& self) { PORK_POST(int r, r == 42); }

struct Wrap final : IClock {
  const IClock& inner;
  // rules: SLV-18
  // expect: stone: not silver: cannot translate to C: reference field 'inner' bound to a const reference parameter
  explicit Wrap(const IClock& i) : inner(i) {}
  // rules: SLV-18
  // expect: stone: not silver: relies on the contract of 'Wrap::now', which leads back to 'Wrap::now': recursion through contracts is not proved to terminate
  int now() const override { return inner.now(); }
};

// rules: SLV-18
// expect: stone: not silver: relies on the contract of 'IClock::now', and the implementation 'Wrap::now' is not silver
int use(const IClock& c) {
  int a[43] = {};
  int r = c.now();
  return a[r];
}
