// Silver finds an index out of bounds, shows the input that reaches it, and
// checks the precondition of the fixed function at every call.
// Run from this directory (needs cbmc):
//   pork --silver --silver-counterexample silver.cpp -- -std=c++23 -I../../include

#include <array>
#include <pork/annotations.hpp>

// Mean of the first 'count' bytes from a sensor buffer.
int average(const std::array<unsigned char, 8>& samples, int count) {
  PORK_PRE(count >= 1 && count <= 8);
  int sum = 0;
  for (int i = 0; i <= count; ++i) {
    sum += samples[i];
  }
  return sum / count;
}

// Fixed: '<' instead of '<='.
int average_fixed(const std::array<unsigned char, 8>& samples, int count) {
  PORK_PRE(count >= 1 && count <= 8);
  int sum = 0;
  for (int i = 0; i < count; ++i) {
    sum += samples[i];
  }
  return sum / count;
}

// Callers: the precondition of average_fixed is checked at every call.

// Rejected: passes a count the buffer does not have.
int too_many(const std::array<unsigned char, 8>& samples) {
  return average_fixed(samples, 9);
}

// Rejected: passes on whatever it gets, without checking.
int unchecked(const std::array<unsigned char, 8>& samples, int n) {
  return average_fixed(samples, n);
}

// Silver: checks first.
int checked(const std::array<unsigned char, 8>& samples, int n) {
  if (n < 1 || n > 8) {
    return 0;
  }
  return average_fixed(samples, n);
}
