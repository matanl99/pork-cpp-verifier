// Family 1: integer promotion when signed and unsigned operands mix
// ([conv.prom], [expr.arith.conv]). Two 8-bit inputs.
#include <pork/annotations.hpp>

#include <cstdint>

// unsigned char and signed char both promote to int: the difference is
// exact.
// reference: holds
int spread(std::uint8_t a, std::int8_t b) {
  PORK_POST(int r, r == static_cast<int>(a) - static_cast<int>(b) && r >= -127 && r <= 383);
  return a - b;
}

// The int difference converted to unsigned wraps when b > a: the claim
// that the result stays below 256 is false.
// reference: broken
unsigned distance_wrong(std::uint8_t a, std::uint8_t b) {
  PORK_POST(unsigned r, r <= 255U);
  unsigned d = static_cast<unsigned>(a - b);
  return d;
}

// With a precondition the same conversion is exact.
// reference: holds
unsigned distance(std::uint8_t a, std::uint8_t b) {
  PORK_PRE(a >= b);
  PORK_POST(unsigned r, r <= 255U && r + b == a);
  unsigned d = static_cast<unsigned>(a - b);
  return d;
}

// int compared with unsigned: the int is converted, so -1 < 1u is false.
// reference: holds
bool below(std::int8_t a, std::uint8_t b) {
  PORK_POST(bool r, r == (a >= 0 && static_cast<unsigned>(a) < 1U * b));
  return a < static_cast<int>(b) && static_cast<unsigned>(a) < static_cast<unsigned>(b);
}

// The claim that the mixed comparison agrees with the mathematical one is
// false for negative a.
// reference: broken
bool below_wrong(std::int8_t a, std::uint8_t b) {
  PORK_POST(bool r, r == (static_cast<int>(a) < static_cast<int>(b)));
  return static_cast<unsigned>(a) < static_cast<unsigned>(b);
}

#ifdef PORK_EXHAUSTIVE
#include <pork/exhaustive.hpp>
using pork_exhaustive::broken;
using pork_exhaustive::holds;
using pork_exhaustive::Log;
using pork_exhaustive::Outcome;
using pork_exhaustive::skip;

PORK_EXHAUSTIVE_CASES(
    {"spread",
     [](std::uint8_t a, std::uint8_t b8, Log& log) -> Outcome {
       auto b = static_cast<std::int8_t>(b8);
       int r = spread(a, b);
       log.value("a", a);
       log.value("b", b);
       log.value("r", r);
       log.branch(b < 0 ? 0 : 1);
       long long exact = static_cast<long long>(a) - b;
       return r == exact && r >= -127 && r <= 383 ? holds : broken;
     }},
    {"distance_wrong",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       unsigned r = distance_wrong(a, b);
       log.value("a", a);
       log.value("b", b);
       log.value("r", r);
       log.branch(a >= b ? 0 : 1);
       return r <= 255U ? holds : broken;
     }},
    {"distance",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       if (!(a >= b)) return skip;
       unsigned r = distance(a, b);
       log.value("a", a);
       log.value("b", b);
       log.value("r", r);
       log.branch(a == b ? 0 : 1);
       return r <= 255U && r + b == a ? holds : broken;
     }},
    {"below",
     [](std::uint8_t a8, std::uint8_t b, Log& log) -> Outcome {
       auto a = static_cast<std::int8_t>(a8);
       bool r = below(a, b);
       log.value("a", a);
       log.value("b", b);
       log.value("r", r);
       log.branch(r ? 1 : 0);
       return r == (a >= 0 && a < b) ? holds : broken;
     }},
    {"below_wrong",
     [](std::uint8_t a8, std::uint8_t b, Log& log) -> Outcome {
       auto a = static_cast<std::int8_t>(a8);
       bool r = below_wrong(a, b);
       log.value("a", a);
       log.value("b", b);
       log.value("r", r);
       log.branch(a < 0 ? 0 : 1);
       return r == (a < b) ? holds : broken;
     }})
#endif
