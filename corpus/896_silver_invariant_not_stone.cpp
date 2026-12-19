// pork-args: --silver
//
// SLV-19: a type invariant that calls a function with no definition here is
// not Stone; a function that relies on it is not Silver, and says why,
// instead of a C program that does not compile.

#include <pork/annotations.hpp>

struct Gauge {
  int level{0};
  [[nodiscard]] bool calibrated() const;
  // rules: STN-23
  // expect: not-stone: calls 'Gauge::calibrated' with no definition in the analysed sources
  PORK_INVARIANT(calibrated());
};

// rules: SLV-19
// expect: stone: not silver (callee): relies on 'Gauge::pork_invariant', which is not stone
int reading(const Gauge& g) { return g.level > 0 ? g.level : 0; }
