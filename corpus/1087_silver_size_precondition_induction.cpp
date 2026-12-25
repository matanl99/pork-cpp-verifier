// pork-args: --silver --silver-timeout=30
//
// SLV-189 with SLV-125, the two cases of 921_silver_size_precondition.cpp
// whose proofs take longer: a precondition above the model's size is no
// bound, and the loop goes by induction. With ESBMC their proofs take
// about 8 s of the default 10, and on a busy machine they ran out of
// time: 30 s here.

// std-trust: builtin
#include <pork/annotations.hpp>
#include <span>

// Above the model's size a precondition is no bound; here the range-for
// goes by induction (SLV-125), with no bound at all.
// rules: SLV-189, SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
int sum_below_20(std::span<const int> r) {
  PORK_PRE(r.size() < 20);
  int s = 0;
  for (int x : r) s = (s + x % 1000) % 1000;
  return s;
}

// A loop that writes the elements of a span of integers goes by induction
// too (SLV-125): no bound.
// rules: SLV-189, SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
int clamp_below_20(std::span<int> r) {
  PORK_PRE(r.size() < 20);
  int s = 0;
  for (int& x : r) { x = x % 1000; s = (s + x) % 1000; }
  return s;
}
