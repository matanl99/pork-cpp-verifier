// pork-args: --silver
//
// SLV-238: an engine of <random> is opaque state whose calls give any
// value in [min(), max()]; the uniform distributions and
// bernoulli_distribution check their preconditions and give any value
// within their parameters.

// std-trust: builtin
#include <random>

// rules: SLV-238
// expect: silver: assuming
int roll() {
  std::mt19937 g(42);
  std::uniform_int_distribution<int> d(1, 6);
  return d(g);
}

// rules: SLV-238
// expect: silver: assuming
int share(std::mt19937& g) {
  std::uniform_int_distribution<int> d(1, 6);
  return 60 / d(g);
}

// Zero is in [0, 6].
// rules: SLV-238
// expect: stone: not silver (error): division by zero
int share_from_zero(std::mt19937& g) {
  std::uniform_int_distribution<int> d(0, 6);
  return 60 / d(g);
}

// rules: SLV-238
// expect: stone: not silver (error): precondition of 'std::uniform_int_distribution': a <= b
int up_to(std::mt19937& g, int n) {
  std::uniform_int_distribution<int> d(0, n);
  return d(g);
}

// rules: SLV-238
// expect: silver: assuming
int up_to_checked(std::mt19937& g, int n) {
  if (n < 0) return 0;
  std::uniform_int_distribution<int> d(0, n);
  return d(g);
}

// rules: SLV-238
// expect: silver: assuming
double scaled(std::mt19937_64& g) {
  std::uniform_real_distribution<double> d;
  return 1.0 / (d(g) + 1.0);
}

// rules: SLV-238
// expect: stone: not silver (error): precondition of 'std::bernoulli_distribution': 0 <= p && p <= 1
bool flip(std::minstd_rand& g, double p) {
  std::bernoulli_distribution b(p);
  return b(g);
}

// minstd_rand's values are in [1, 2147483646]: never zero.
// rules: SLV-238
// expect: silver: assuming
unsigned long per_draw(std::minstd_rand& g) { return 4000000000ul / g(); }

// mt19937_64's top bit may be zero.
// rules: SLV-238
// expect: stone: not silver (error): division by zero
unsigned long long per_top_bit(std::mt19937_64& g) { return 100 / (g() >> 63); }

// rules: SLV-238
// expect: stone: not silver (not supported yet): Silver does not handle type std::normal_distribution
bool positive(std::mt19937& g) {
  std::normal_distribution<double> d;
  return d(g) > 0;
}
