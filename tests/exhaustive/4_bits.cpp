// Family 4: bit operations: rotate, shift counts, masks and sign conversion.
// Shift counts are bounded by a precondition, so the reference has defined
// behaviour on every allowed input.
#include <pork/annotations.hpp>

#include <cstdint>

// reference: holds
std::uint8_t rotate_left(std::uint8_t x, unsigned s) {
  PORK_PRE(s < 8);
  PORK_POST(std::uint8_t r, s != 0 || r == x);
  if (s == 0) return x;
  return static_cast<std::uint8_t>((x << s) | (x >> (8 - s)));
}

// An unsigned shift wraps: the claim that it never shrinks is false.
// reference: broken
unsigned widen_wrong(std::uint8_t x, unsigned s) {
  PORK_PRE(s < 32);
  PORK_POST(unsigned r, r >= x);
  return static_cast<unsigned>(x) << s;
}

// The value of the same bits as a signed byte ([conv.integral], modulo 2^8).
// reference: holds
int as_signed(std::uint8_t x) {
  PORK_POST(int r, r == (x >= 128 ? x - 256 : x));
  return static_cast<std::int8_t>(x);
}

// The mask of the n low bits is 255 for n = 8: the claim r < 255 is false.
// reference: broken
unsigned low_mask_wrong(unsigned n) {
  PORK_PRE(n <= 8);
  PORK_POST(unsigned r, r < 255U);
  return (1U << n) - 1U;
}

#ifdef PORK_EXHAUSTIVE
#include <pork/exhaustive.hpp>
using pork_exhaustive::broken;
using pork_exhaustive::holds;
using pork_exhaustive::Log;
using pork_exhaustive::Outcome;
using pork_exhaustive::skip;

PORK_EXHAUSTIVE_CASES(
    {"rotate_left",
     [](std::uint8_t x, std::uint8_t s, Log& log) -> Outcome {
       if (!(s < 8)) return skip;
       std::uint8_t r = rotate_left(x, s);
       log.value("x", x);
       log.value("s", s);
       log.value("r", r);
       log.branch(s == 0 ? 0 : 1);
       unsigned expected = s == 0 ? x : ((x << s) | (x >> (8 - s))) & 0xFFU;
       return r == expected && (s != 0 || r == x) ? holds : broken;
     }},
    {"widen_wrong",
     [](std::uint8_t x, std::uint8_t s, Log& log) -> Outcome {
       if (!(s < 32)) return skip;
       unsigned r = widen_wrong(x, s);
       log.value("x", x);
       log.value("s", s);
       log.value("r", r);
       log.branch(s >= 24 ? 0 : 1);
       return r >= x ? holds : broken;
     }},
    {"as_signed",
     [](std::uint8_t x, std::uint8_t, Log& log) -> Outcome {
       int r = as_signed(x);
       log.value("x", x);
       log.value("r", r);
       log.branch(x >= 128 ? 0 : 1);
       return r == (x >= 128 ? x - 256 : x) ? holds : broken;
     }},
    {"low_mask_wrong",
     [](std::uint8_t n, std::uint8_t, Log& log) -> Outcome {
       if (!(n <= 8)) return skip;
       unsigned r = low_mask_wrong(n);
       log.value("n", n);
       log.value("r", r);
       log.branch(n == 8 ? 0 : 1);
       return r < 255U ? holds : broken;
     }})
#endif
