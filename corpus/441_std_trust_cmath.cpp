// The built-in std trust has the <cmath> functions of floating-point values
// (STN-4): a domain, pole or range error gives NaN, an infinity or zero, and
// at most writes errno, which Stone code cannot read. Functions with a pointer
// argument and lgamma (which writes the global signgam) are left out.
// std-trust: builtin
#include <cmath>
#include <math.h>

// rules: STN-4
// expect: stone: assuming std::atan2, std::exp, std::floor, std::log, std::pow, std::round, std::sin, std::sqrt
double formula(double x) {
  return std::sqrt(x) + std::pow(x, 2.0) + std::exp(x) + std::log(x) + std::floor(x) + std::round(x) +
         std::sin(x) + std::atan2(x, 1.0);
}

// The C names from <math.h> are the same functions (STN-24).
// rules: STN-4, STN-24
// expect: stone: assuming std::exp, std::fabs, std::floor, std::pow, std::sqrt
double c_names(double x) { return sqrt(x) + pow(x, 2) + exp(x) + floor(x) + fabs(x); }

// An integer argument is converted to double.
// rules: STN-4
// expect: stone: assuming std::pow, std::sqrt
double integer_argument(int x) { return std::sqrt(x) + std::pow(x, 3); }

// rules: STN-4
// expect: stone: assuming std::isinf, std::isnan, std::signbit
bool classify(double x) { return std::isnan(x) || std::isinf(x) || std::signbit(x); }

// frexp writes through a pointer: not trusted, and the write stands next
// to a read of what it may change.
// rules: STN-4, STN-21
// expect: not-stone: side effect inside expression: call to 'frexp' modifies its arguments
double mantissa(double x) {
  int e = 0;
  return std::frexp(x, &e) + e;
}

// lgamma writes the global signgam in glibc: not trusted.
// rules: STN-4
// expect: not-stone: calls 'lgamma' with no definition
double log_gamma(double x) { return std::lgamma(x); }
