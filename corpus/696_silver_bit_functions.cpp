// pork-args: --silver
//
// SLV-153: the functions of <bit> have exact contracts, for every unsigned
// type: a postcondition on their result holds when it holds for every
// argument, and fails when one argument breaks it.
// std-trust: builtin

#include <pork/annotations.hpp>

#include <bit>
#include <cstdint>

// rules: SLV-153
// expect: silver: assuming std::popcount
int set_bits(unsigned x) {
  PORK_POST(int n, n >= 0 && n <= 32 && (n == 0) == (x == 0));
  return std::popcount(x);
}

// rules: SLV-153
// expect: silver: assuming std::popcount
int free_blocks(std::uint64_t used) {
  PORK_POST(int n, n >= 0 && n <= 64 && (n == 64) == (used == 0));
  return std::popcount(~used);
}

// All bits set gives 32.
// rules: SLV-153
// expect: stone: not silver: postcondition of 'too_small_bound'
int too_small_bound(unsigned x) {
  PORK_POST(int n, n <= 31);
  return std::popcount(x);
}

// The width, the zeros and the ones of one value fit together.
// rules: SLV-153
// expect: silver: assuming
bool widths_agree(std::uint16_t x) {
  PORK_POST(bool ok, ok);
  return std::bit_width(x) + std::countl_zero(x) == 16 && std::countr_zero(x) + std::countr_one(x) <= 16 &&
         std::has_single_bit(x) == (x != 0 && std::bit_floor(x) == x);
}

// A rotation by a negative shift turns the other way.
// rules: SLV-153
// expect: silver: assuming
bool rotations_agree(std::uint8_t x, int s) {
  PORK_PRE(s > -100 && s < 100);
  PORK_POST(bool ok, ok);
  return std::rotl(x, -s) == std::rotr(x, s);
}

// The next power of two of a value above 2^31 is not an unsigned int.
// rules: SLV-153
// expect: stone: not silver: precondition of 'std::bit_ceil': the result is representable in its type
unsigned next_power(unsigned x) { return std::bit_ceil(x); }

// rules: SLV-153
// expect: silver: assuming std::bit_ceil
unsigned next_power_checked(unsigned x) {
  PORK_PRE(x <= 0x80000000u);
  PORK_POST(unsigned p, p >= x && std::has_single_bit(p));
  return std::bit_ceil(x);
}
