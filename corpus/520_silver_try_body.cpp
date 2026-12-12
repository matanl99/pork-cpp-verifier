// pork-args: --silver
//
// SLV-43, STN-175: Silver translates a try block as its body. Every throw in
// it stays a check that it cannot be reached, so a silver function never
// enters a handler. A body that may throw is still a finding.
// std-trust: builtin
#include <cmath>
#include <stdexcept>
#include <vector>

// rules: SLV-43
// expect: silver: assuming
double wave(double x) {
  if (!(x >= 0.0)) return 0.0;
  try {
    return std::cyl_bessel_j(0.0, x);
  } catch (const std::domain_error&) {
    return -1.0;
  }
}

// rules: SLV-43
// expect: stone: not silver: std::cyl_bessel_j throws std::domain_error
double wave_caught(double x) {
  try {
    return std::cyl_bessel_j(0.0, x);
  } catch (const std::domain_error&) {
    return 0.0;
  }
}

// rules: SLV-43
// expect: silver: assuming
int slot_checked(const std::vector<int>& slots, std::size_t i) {
  if (i >= slots.size()) return 0;
  try {
    return slots.at(i);
  } catch (const std::out_of_range&) {
    return -1;
  }
}

// rules: SLV-43
// expect: stone: not silver: throw std::invalid_argument is reachable
static int positive(int x) {
  if (x < 0) throw std::invalid_argument("negative");
  return x;
}

// A throw in a function called from the try block is checked too.
// rules: SLV-43
// expect: stone: not silver: throw std::invalid_argument is reachable
int positive_or_zero(int x) {
  try {
    return positive(x);
  } catch (std::invalid_argument const&) {
    return 0;
  }
}

// rules: SLV-43
// expect: silver: assuming
int clamped_positive(int x) {
  if (x < 0) return 0;
  try {
    return positive(x);
  } catch (std::invalid_argument const&) {
    return 0;
  }
}

// rules: SLV-43
// expect: stone: not silver: division by zero
int ratio(int a, int b) {
  try {
    return a / b;
  } catch (...) {
    return 0;
  }
}
