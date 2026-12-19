// The library: silver under its precondition, silver without one, and a
// function that is Stone but not Silver (it may overflow).
#include "divide.hpp"

#include <pork/annotations.hpp>

namespace divide {

int quotient(int a, int b) {
  PORK_PRE(b != 0);
  PORK_PRE(!(a == -2147483647 - 1 && b == -1));
  return a / b;
}

int halve(int a) { return a / 2; }

int bump(int a) { return a + 1; }

// Silver, but its precondition calls another function: the receipt
// carries no contract for it.
bool positive(int a) { return a > 0; }

int decrement(int a) {
  PORK_PRE(positive(a));
  return a - 1;
}

}  // namespace divide
