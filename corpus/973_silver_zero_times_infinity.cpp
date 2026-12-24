// pork-args: --silver
// std-trust: builtin
//
// SLV-196: a zero times an infinity is a NaN, in either order of the
// operands. The prover's own check sees the infinity only as the left
// operand, so the translation asserts the other order before the product.

#include <bit>
#include <cmath>
#include <cstdint>

#include "pork/annotations.hpp"

// rules: SLV-196
// expect: silver: assuming
double infinite() { return std::bit_cast<double>(std::uint64_t{0x7ff0000000000000}); }

// x can be zero.
// rules: SLV-196
// expect: stone: not silver: NaN on * in x * s
// expect[esbmc]: stone: not silver: NaN on
double zero_on_the_left(double x) {
  PORK_PRE(x >= 0.0 && x <= 1.0);
  double s = infinite();
  return x * s;
}

// rules: SLV-196
// expect: stone: not silver: NaN on * in s * x
// expect[esbmc]: stone: not silver: NaN on
double zero_on_the_right(double x) {
  PORK_PRE(x >= 0.0 && x <= 1.0);
  double s = infinite();
  return s * x;
}

// Away from zero the product is an infinity, which is no error here.
// rules: SLV-196
// expect: silver: assuming
double never_zero(double x) {
  PORK_PRE(x >= 0.5 && x <= 1.0);
  double s = infinite();
  return x * s;
}

// rules: SLV-196
// expect: stone: not silver: NaN on * in x *= s
// expect[esbmc]: stone: not silver: NaN on
double assigned(double x) {
  PORK_PRE(x >= 0.0 && x <= 1.0);
  double s = infinite();
  x *= s;
  return x;
}

// rules: SLV-196
// expect: stone: not silver: NaN on *
// expect[esbmc]: stone: not silver: NaN on
double constant_zero() { return 0.0 * infinite(); }

// An operand that is a call is evaluated once, into a local.
// rules: SLV-196
// expect: stone: not silver: NaN on *
// expect[esbmc]: stone: not silver: NaN on
double of_calls(double x) {
  PORK_PRE(x >= 0.0 && x <= 1.0);
  return std::floor(x) * infinite();
}

// rules: SLV-196
// expect: stone: not silver: NaN on * in x * s
// expect[esbmc]: stone: not silver: NaN on
float single(float x) {
  PORK_PRE(x >= 0.0f && x <= 1.0f);
  float s = std::bit_cast<float>(std::uint32_t{0x7f800000});
  return x * s;
}

// rules: SLV-196
// expect: stone: not silver: NaN on *
// expect[esbmc]: stone: not silver: NaN on
double whole_number_zero(int n) {
  PORK_PRE(n >= 0 && n <= 10);
  return n * infinite();
}

// Finite operands: nothing new to find.
// rules: SLV-196
// expect: silver
double finite(double x, double y, double z) {
  PORK_PRE(x >= -10.0 && x <= 10.0 && y >= -10.0 && y <= 10.0 && z >= 0.0 && z <= 1.0);
  return x * y * z + x * 0.5 + 2.0 * y;
}

// rules: SLV-196
// expect: silver
int narrowed(int n, double x) {
  PORK_PRE(n >= 0 && n <= 10 && x >= 0.0 && x <= 10.0);
  n *= x;
  return n;
}

// A chain of products: each one has its check, and a long operand is held
// in a local so that the program does not grow with the length.
// rules: SLV-196
// expect: stone: not silver: NaN on * in a * b * c * d * e * s
// expect[esbmc]: stone: not silver: NaN on
double chain(double a, double b, double c, double d, double e) {
  PORK_PRE(a >= 0.0 && a <= 1.0 && b >= 0.0 && b <= 1.0 && c >= 0.0 && c <= 1.0 && d >= 0.0 && d <= 1.0 && e >= 0.0 &&
           e <= 1.0);
  double s = infinite();
  return a * b * c * d * e * s;
}

struct Levels {
  double hull = 0.0;
  double shield = 0.0;

  // rules: SLV-196
  // expect: stone: not silver: NaN on * in hull * s
  // expect[esbmc]: stone: not silver: NaN on
  double scaled() const {
    PORK_PRE(hull >= 0.0 && hull <= 1.0);
    double s = infinite();
    return hull * s;
  }
};
