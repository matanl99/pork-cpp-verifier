// pork-args: --silver
// std-trust: builtin
// On x87 the sum below rounds back to one. A binary128 model would
// distinguish the sum from one and miss the division by zero.
#include <complex>
#include <pork/annotations.hpp>

// rules: SLV-2
// expect: stone: not silver: Silver does not handle long double values in the target's x87 80-bit format
int quotient(double delta) {
  long double one = 1.0;
  long double sum = one + static_cast<long double>(delta);
  return 7 / (sum == one ? 0 : 1);
}

// rules: SLV-2, SLV-4
// expect: stone: not silver: Silver does not handle 'quotient'
int small_delta() { return quotient(0x1p-70); }

// rules: SLV-2, SLV-236
// expect: stone: not silver: Silver does not handle long double values in the target's x87 80-bit format
double complex_distance(double delta) {
  std::complex<long double> a{1.0, 0.0};
  std::complex<long double> b{static_cast<long double>(delta), 0.0};
  return static_cast<double>((a + b).real() - a.real());
}

// rules: SLV-2
// expect: stone: not silver: Silver does not handle long double values in the target's x87 80-bit format
int wide_temporary(int delta) {
  return static_cast<long double>(delta) + 1.0L > 1.0L ? 1 : 0;
}

// The type's size is provided by Clang. It needs no representation in C.
// rules: SLV-2
// expect: silver
unsigned long target_size() {
  PORK_POST(unsigned long r, r == 16);
  return sizeof(long double);
}
