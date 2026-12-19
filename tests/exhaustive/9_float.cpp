// Family 9: floating point with chosen values: +-0, the smallest
// subnormal, the smallest normal, ordinary values, +-1e30, +-max, +-inf and
// NaN. Silver's inputs are finite (a NaN or an infinity is no valid float
// input, SLV-9): the reference skips the non-finite values, so the
// comparison covers the finite ones of the table only.
#include <pork/annotations.hpp>

#include <cstdint>

// reference: holds
float clamp01(float x) {
  PORK_POST(float r, r >= 0.0F && r <= 1.0F);
  if (!(x > 0.0F)) return 0.0F;
  if (x > 1.0F) return 1.0F;
  return x;
}

// -0.0f == +0.0f: the claim that negating always changes the value is
// false at zero.
// reference: broken
float negate_wrong(float x) {
  PORK_POST(float r, r != x);
  return -x;
}

// reference: holds
float half(float x) {
  PORK_POST(float r, x >= 0.0F ? (r >= 0.0F && r <= x) : (r <= 0.0F && r >= x));
  return x * 0.5F;
}

// 1e30f + 1 rounds back to 1e30f: the claim that adding one grows the
// value is false for large values.
// reference: broken
float plus_one_wrong(float x) {
  PORK_PRE(x >= -1e30F && x <= 1e30F);
  PORK_POST(float r, r > x);
  return x + 1.0F;
}

#ifdef PORK_EXHAUSTIVE
#include <pork/exhaustive.hpp>

#include <bit>
#include <cmath>
#include <limits>
using pork_exhaustive::broken;
using pork_exhaustive::holds;
using pork_exhaustive::Log;
using pork_exhaustive::Outcome;
using pork_exhaustive::skip;

namespace {
// a < 16 picks a value; the other inputs are not used.
float value_of(std::uint8_t a) {
  constexpr float table[16] = {
      0.0F, -0.0F, std::numeric_limits<float>::denorm_min(), -std::numeric_limits<float>::denorm_min(),
      std::numeric_limits<float>::min(), 0.5F, 1.0F, -1.0F, 3.0F, 1e30F, -1e30F,
      std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(),
      std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(),
      std::numeric_limits<float>::quiet_NaN()};
  return table[a];
}
bool chosen(std::uint8_t a, std::uint8_t b) { return a < 16 && b == 0 && std::isfinite(value_of(a)); }
}  // namespace

PORK_EXHAUSTIVE_CASES(
    {"clamp01",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       if (!chosen(a, b)) return skip;
       float x = value_of(a);
       float r = clamp01(x);
       log.value("x_bits", std::bit_cast<std::uint32_t>(x));
       log.value("r_bits", std::bit_cast<std::uint32_t>(r));
       log.branch(x > 1.0F ? 2 : x > 0.0F ? 1 : 0);
       return r >= 0.0F && r <= 1.0F ? holds : broken;
     }},
    {"negate_wrong",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       if (!chosen(a, b)) return skip;
       float x = value_of(a);
       float r = negate_wrong(x);
       log.value("x_bits", std::bit_cast<std::uint32_t>(x));
       log.value("r_bits", std::bit_cast<std::uint32_t>(r));
       log.branch(std::signbit(x) ? 1 : 0);
       return r != x ? holds : broken;
     }},
    {"half",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       if (!chosen(a, b)) return skip;
       float x = value_of(a);
       float r = half(x);
       log.value("x_bits", std::bit_cast<std::uint32_t>(x));
       log.value("r_bits", std::bit_cast<std::uint32_t>(r));
       log.branch(x >= 0.0F ? 0 : 1);
       return (x >= 0.0F ? (r >= 0.0F && r <= x) : (r <= 0.0F && r >= x)) ? holds : broken;
     }},
    {"plus_one_wrong",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       if (!chosen(a, b)) return skip;
       float x = value_of(a);
       if (!(x >= -1e30F && x <= 1e30F)) return skip;
       float r = plus_one_wrong(x);
       log.value("x_bits", std::bit_cast<std::uint32_t>(x));
       log.value("r_bits", std::bit_cast<std::uint32_t>(r));
       log.branch(x >= 1e8F ? 0 : 1);
       return r > x ? holds : broken;
     }})
#endif
