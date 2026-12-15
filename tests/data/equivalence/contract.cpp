// The equivalence check's self-test: the caller sees clamp_to_ten through its
// postcondition (an arbitrary result in [0, 10]), so its C version is an
// abstraction and is not compared.
#include <pork/annotations.hpp>

int clamp_to_ten(int a) {
  PORK_POST(int r, r >= 0 && r <= 10);
  return a < 0 ? 0 : a > 10 ? 10 : a;
}

int twice_clamped(int a) { return clamp_to_ten(a) + clamp_to_ten(a); }
