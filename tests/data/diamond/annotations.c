/* PORK_EQUIVALENT from <pork/annotations.h> in C. */
#include <pork/annotations.h>

unsigned bits(unsigned v, unsigned lo, unsigned hi) {
  PORK_PRE(lo <= hi && hi < 31);
  unsigned out = 0;
  for (unsigned i = hi + 1; i > lo; --i) out = (out << 1) | ((v >> (i - 1)) & 1u);
  return out;
}
PORK_EQUIVALENT(bits) unsigned bits_masked(unsigned v, unsigned lo, unsigned hi) {
  PORK_PRE(lo <= hi && hi < 31);
  return (v & ((2u << hi) - 1u)) >> lo;
}
PORK_EQUIVALENT(bits) unsigned bits_short_mask(unsigned v, unsigned lo, unsigned hi) {
  PORK_PRE(lo <= hi && hi < 31);
  return (v & ((1u << hi) - 1u)) >> lo;
}
