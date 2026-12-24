#include <pork/annotations.hpp>

// Together these properties specify the maximum exactly.
int maximum(int a, int b) {
  PORK_POST(int r, r >= a && r >= b);
  PORK_POST(int r, r == a || r == b);
  return a > b ? a : b;
}

// The same implementation, with no functional claim.
int unchecked_maximum(int a, int b) {
  return a > b ? a : b;
}

// Safe arithmetic, wrong result. Ask for --silver-counterexample.
int broken_maximum(int a, int b) {
  PORK_POST(int r, r >= a && r >= b);
  PORK_POST(int r, r == a || r == b);
  return a < b ? a : b;
}

// Check the change to a reference against its value on entry.
void withdraw(int& balance, int amount) {
  PORK_PRE(amount >= 0 && balance >= amount);
  PORK_POST(void, balance == PORK_OLD(balance) - amount);
  balance -= amount;
}

// The caller can use the proved contract of maximum.
int nonnegative(int x) {
  PORK_POST(int r, r >= 0);
  return maximum(x, 0);
}
