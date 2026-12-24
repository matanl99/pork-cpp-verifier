// PORK_EQUIVALENT in the corpus (--diamond): a relation that holds gives
// diamond; a difference, or an input of the reference that the
// implementation excludes, leaves the implementation Stone with the reason.
// The reference itself is checked as Silver.
// pork-args: --diamond
// std-trust: builtin
#include <pork/annotations.hpp>

// rules: SLV-3
// expect: silver
unsigned limit(unsigned x) {
  if (x > 200) return 200;
  return x;
}

// rules: DIA-1, DIA-4, DIA-6
// expect: diamond
PORK_EQUIVALENT(limit) unsigned limit_other_way(unsigned x) {
  return x < 200 ? x : 200;
}

// Off by one at 200: the outputs differ.
// rules: DIA-4, DIA-6
// expect: stone: not silver (error): PORK_EQUIVALENT: different observable results
PORK_EQUIVALENT(limit) unsigned limit_off(unsigned x) {
  return x < 200 ? x : 199;
}

// rules: SLV-17
// expect: silver
int half(int x) {
  PORK_PRE(x >= 0);
  return x / 2;
}

// The same domain, another body.
// rules: DIA-3, DIA-6
// expect: diamond
PORK_EQUIVALENT(half) int half_shift(int x) {
  PORK_PRE(x >= 0);
  return x >> 1;
}

// The implementation excludes inputs that the reference allows.
// rules: DIA-3, DIA-6
// expect: stone: not silver (error): PORK_EQUIVALENT: reference input excluded by implementation
PORK_EQUIVALENT(half) int half_small(int x) {
  PORK_PRE(x >= 0 && x < 100);
  return x / 2;
}
