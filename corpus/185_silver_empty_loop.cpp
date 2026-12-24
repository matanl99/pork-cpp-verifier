// pork-args: --silver
//
// En loop utan satser som inte slutar (SLV-16). cbmc och ESBMC gör annars
// om `while (c) {}` till ett antagande att loopen slutar, och funktionen blev
// Silver. [intro.progress]: en sådan loop är odefinierad (villkoret är inte
// konstant, så även efter P2809). Hittat i en granskning
// (stödmatrisen, false_stone_noreturn).

#include <pork/annotations.hpp>

// Stone lovar inte terminering; Silver gör det inom --unwind.
// rules: SLV-16
// expect: stone: not silver: loop proof reached the unrolling limit of
unsigned spin(unsigned k) {
  // expect-warning: the condition has no effect
  while (k != 0) {
  }
  return 7;
}

// rules: SLV-16
// expect: stone: not silver: loop proof reached the unrolling limit of
unsigned spin_do(unsigned k) {
  do {
    // expect-warning: the condition has no effect
  } while (k != 0);
  return 7;
}

// rules: SLV-16
// expect: stone: not silver: loop proof reached the unrolling limit of
unsigned spin_for(unsigned k) {
  // expect-warning: the condition has no effect
  for (; k != 0;) {
  }
  return 7;
}

// En loop som slutar är fortfarande Silver.
// rules: SLV-16
// expect: silver
unsigned count_down(unsigned k) {
  PORK_PRE(k < 10);
  while (k != 0) k = k - 1;
  return k;
}
