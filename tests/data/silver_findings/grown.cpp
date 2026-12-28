#include <pork/annotations.hpp>

// SLV-81: the entry condition bounds n by 6, but n grows after it, so the
// local limit of 7 steps (from the precondition) is too small, and the
// loop is a finding at that limit. The counter is an unsigned int, which
// is not one of SLV-125's induction counters (a std::size_t or a signed
// type), so the loop is unrolled, not proved by induction.
unsigned grown(unsigned x, unsigned n) {
  PORK_PRE(n <= 6u);
  ++n;
  for (unsigned i = 0; i < n; ++i) x ^= i;
  return x;
}
