// A program that links the library and sees only its header.
#include "divide.hpp"

// The precondition of quotient fails: b is 0.
int by_zero(int a) { return divide::quotient(a, 0); }

// The precondition holds on every path.
int guarded(int a, int b) {
  if (b == 0 || b == -1) return 0;
  return divide::quotient(a, b);
}

// Without a precondition: any result, no error.
int halved(int a) { return divide::halve(a); }

// bump is Stone but not Silver in the library: no contract for it.
int bumped(int a) { return divide::bump(a); }

// decrement is silver in the library, but its contract is not in the receipt.
int decremented(int a) {
  if (a <= 0) return 0;
  return divide::decrement(a);
}
