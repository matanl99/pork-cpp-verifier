// std::min, std::max and std::clamp have exact contracts for every standard
// integer type (SLV-21), the narrow and the unsigned ones included.
// pork-args: --silver
#include <pork/annotations.hpp>

#include <algorithm>
#include <cstdint>

namespace min_max_types {

// rules: SLV-21
// expect: silver: assuming std::min
unsigned min_unsigned(unsigned a, unsigned b) {
  PORK_POST(unsigned r, r <= a && r <= b);
  return std::min(a, b);
}

// rules: SLV-21
// expect: silver: assuming std::max
unsigned max_unsigned(unsigned a, unsigned b) {
  PORK_POST(unsigned r, r >= a && r >= b);
  return std::max(a, b);
}

// rules: SLV-21
// expect: silver: assuming std::min
std::uint8_t min_u8(std::uint8_t a, std::uint8_t b) {
  PORK_POST(std::uint8_t r, r <= a && r <= b);
  return std::min(a, b);
}

// rules: SLV-21
// expect: silver: assuming std::max
std::int8_t max_i8(std::int8_t a, std::int8_t b) {
  PORK_POST(std::int8_t r, r >= a && r >= b);
  return std::max(a, b);
}

// rules: SLV-21
// expect: silver: assuming std::min
char min_char(char a, char b) {
  PORK_POST(char r, r <= a && r <= b);
  return std::min(a, b);
}

// rules: SLV-21
// expect: silver: assuming std::min
short min_short(short a, short b) {
  PORK_POST(short r, r <= a && r <= b);
  return std::min(a, b);
}

// rules: SLV-21
// expect: silver: assuming std::max
std::uint16_t max_u16(std::uint16_t a, std::uint16_t b) {
  PORK_POST(std::uint16_t r, r >= a && r >= b);
  return std::max(a, b);
}

// rules: SLV-21
// expect: silver: assuming std::min
long long min_long_long(long long a, long long b) {
  PORK_POST(long long r, r <= a && r <= b);
  return std::min(a, b);
}

// rules: SLV-21
// expect: silver: assuming std::max
unsigned long long max_unsigned_long_long(unsigned long long a, unsigned long long b) {
  PORK_POST(unsigned long long r, r >= a && r >= b);
  return std::max(a, b);
}

// rules: SLV-21
// expect: silver: assuming std::clamp
unsigned clamp_unsigned(unsigned v) {
  PORK_POST(unsigned r, r >= 10 && r <= 20);
  return std::clamp(v, 10U, 20U);
}

// rules: SLV-21
// expect: silver: assuming std::clamp
std::uint8_t clamp_u8(std::uint8_t v, std::uint8_t hi) {
  PORK_PRE(hi >= 3);
  PORK_POST(std::uint8_t r, r >= 3 && r <= hi);
  return std::clamp(v, std::uint8_t{3}, hi);
}

// The precondition of std::clamp is checked for the new types as well.
// rules: SLV-21
// expect: stone: not silver: precondition of 'std::clamp'
std::uint16_t clamp_any(std::uint16_t v, std::uint16_t lo, std::uint16_t hi) { return std::clamp(v, lo, hi); }

// A wrong promise is still found: the result is not below both arguments.
// rules: SLV-21
// expect: stone: not silver: postcondition
unsigned min_wrong(unsigned a, unsigned b) {
  PORK_POST(unsigned r, r < a);
  return std::min(a, b);
}

}  // namespace min_max_types
