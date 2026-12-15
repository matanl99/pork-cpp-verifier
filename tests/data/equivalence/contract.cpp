// The equivalence check's self-test: the caller sees clamp_to_ten through its
// postcondition (an arbitrary result in [0, 10]); the comparison calls the
// original in its place and checks its result against the postcondition.
#include <pork/annotations.hpp>

int clamp_to_ten(int a) {
  PORK_POST(int r, r >= 0 && r <= 10);
  return a < 0 ? 0 : a > 10 ? 10 : a;
}

int twice_clamped(int a) { return clamp_to_ten(a) + clamp_to_ten(a); }

// one's postcondition does not hold (pork says stone): calling the original
// through it breaks the contract, which pork does not prove.
int one(int a) {
  PORK_POST(int r, r == 1);
  return a > 0 ? 2 : 1;
}

int three_of_one(int a) { return one(a) * 3; }
