// contracts/std.c mot libm: kontrakten för <cmath> är antaganden som Silver
// gör om resultatet, så de får aldrig utesluta vad libm faktiskt ger. Varje
// kontrakt körs här som vanlig kod: nondet_float()/nondet_double() ger libm:s
// svar, __CPROVER_assume blir en kontroll och __CPROVER_assert (förvillkoret)
// avgör om indata alls räknas. Exakta kontrakt jämförs med libm direkt.
//
// Indata: ändliga värden (testramen antar ändliga flyttal, och overflow och
// NaN är fynd) – noll med båda tecknen, subnormala, gränsvärden, heltal och
// halvor kring 2^23/2^52 och slumpade bitmönster. De exakta isnan/isinf/
// isfinite prövas också med NaN och ±∞.
#include <gtest/gtest.h>

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <numeric>
#include <random>
#include <vector>

namespace pork_math_test {
bool preconditionHolds = true;
bool assumptionsHold = true;
float nextFloat = 0.0f;
double nextDouble = 0.0;
}  // namespace pork_math_test

#define __CPROVER_assume(c) (pork_math_test::assumptionsHold = pork_math_test::assumptionsHold && (c))
#define __CPROVER_assert(c, m) (pork_math_test::preconditionHolds = pork_math_test::preconditionHolds && (c))
#define __CPROVER_isnanf(x) std::isnan(x)
#define __CPROVER_isinff(x) std::isinf(x)
#define __CPROVER_isnand(x) std::isnan(x)
#define __CPROVER_isinfd(x) std::isinf(x)
#define _Bool bool

float nondet_float(void) { return pork_math_test::nextFloat; }
double nondet_double(void) { return pork_math_test::nextDouble; }
int nondet_int(void) { return 0; }
long nondet_long(void) { return 0; }
unsigned long nondet_ulong(void) { return 0; }

#include "../../contracts/std.c"

#undef __CPROVER_assume
#undef __CPROVER_assert
#undef _Bool

namespace {

using pork_math_test::assumptionsHold;
using pork_math_test::preconditionHolds;

template <typename T>
std::vector<T> finiteInputs() {
  using L = std::numeric_limits<T>;
  std::vector<T> out = {T(0), -T(0), L::denorm_min(), L::min(), L::max(), L::epsilon(), T(0.25), T(0.5),
                        T(0.75), T(1), T(1.5), T(2), T(2.5), T(3.5), T(1e10), T(3.14159)};
  for (T edge : {T(1ull << (L::digits - 1)), T(1ull << L::digits)})
    for (T x : {edge, std::nextafter(edge, T(0)), std::nextafter(edge, L::max()), edge + T(0.5), edge - T(0.5)})
      out.push_back(x);
  for (int k = -10; k <= 10; ++k) {
    out.push_back(T(k));
    out.push_back(T(k) + T(0.5));
    out.push_back(std::nextafter(T(k) + T(0.5), T(0)));
    out.push_back(std::nextafter(T(k) + T(0.5), T(100)));
    out.push_back(std::nextafter(T(k), T(-100)));
    out.push_back(std::nextafter(T(k), T(100)));
  }
  using U = std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>;
  std::mt19937_64 random(20260);
  while (out.size() < 200000) {
    T x = std::bit_cast<T>(static_cast<U>(random()));
    if (std::isfinite(x)) out.push_back(x);
  }
  std::size_t n = out.size();
  for (std::size_t i = 0; i < n; ++i) out.push_back(-out[i]);
  return out;
}

// Ett relationskontrakt: med libm:s svar som nondet ska förvillkoret avgöra
// och, när det håller, alla antaganden gälla.
template <typename T, typename Contract, typename Libm>
void checkRelation(const char* name, Contract contract, Libm libm) {
  int checked = 0;
  for (T x : finiteInputs<T>()) {
    T expected = libm(x);
    if constexpr (sizeof(T) == 4) pork_math_test::nextFloat = expected;
    else pork_math_test::nextDouble = expected;
    preconditionHolds = true;
    assumptionsHold = true;
    T r = contract(x);
    if (!preconditionHolds) continue;
    ++checked;
    ASSERT_TRUE(assumptionsHold) << name << "(" << x << ") = " << expected << " is excluded by the contract";
    ASSERT_EQ(std::bit_cast<std::uint64_t>(double(r)), std::bit_cast<std::uint64_t>(double(expected))) << name;
  }
  EXPECT_GT(checked, 100000) << name;
}

TEST(MathContracts, Floor) {
  checkRelation<float>("floor", std__floor__float, [](float x) { return std::floor(x); });
  checkRelation<double>("floor", std__floor__double, [](double x) { return std::floor(x); });
}

TEST(MathContracts, Ceil) {
  checkRelation<float>("ceil", std__ceil__float, [](float x) { return std::ceil(x); });
  checkRelation<double>("ceil", std__ceil__double, [](double x) { return std::ceil(x); });
}

TEST(MathContracts, Trunc) {
  checkRelation<float>("trunc", std__trunc__float, [](float x) { return std::trunc(x); });
  checkRelation<double>("trunc", std__trunc__double, [](double x) { return std::trunc(x); });
}

TEST(MathContracts, Round) {
  checkRelation<float>("round", std__round__float, [](float x) { return std::round(x); });
  checkRelation<double>("round", std__round__double, [](double x) { return std::round(x); });
}

TEST(MathContracts, Sqrt) {
  checkRelation<float>("sqrt", std__sqrt__float, [](float x) { return std::sqrt(x); });
  checkRelation<double>("sqrt", std__sqrt__double, [](double x) { return std::sqrt(x); });
}

TEST(MathContracts, SqrtPreconditionRejectsNegatives) {
  preconditionHolds = true;
  pork_math_test::nextDouble = 0.0;
  std__sqrt__double(-1.0);
  EXPECT_FALSE(preconditionHolds);
}

TEST(MathContracts, Hypot) {
  for (bool isFloat : {true, false}) {
    std::vector<double> xs;
    if (isFloat)
      for (float x : finiteInputs<float>()) xs.push_back(x);
    else
      xs = finiteInputs<double>();
    std::mt19937_64 random(7);
    int checked = 0;
    for (int i = 0; i < 400000; ++i) {
      double x = xs[random() % xs.size()], y = xs[random() % xs.size()];
      preconditionHolds = true;
      assumptionsHold = true;
      if (isFloat) {
        float expected = std::hypot(float(x), float(y));
        pork_math_test::nextFloat = expected;
        std__hypot__float__float(float(x), float(y));
        if (!preconditionHolds) continue;
        ASSERT_TRUE(assumptionsHold) << "hypot(" << float(x) << ", " << float(y) << ") = " << expected;
      } else {
        double expected = std::hypot(x, y);
        pork_math_test::nextDouble = expected;
        std__hypot__double__double(x, y);
        if (!preconditionHolds) continue;
        ASSERT_TRUE(assumptionsHold) << "hypot(" << x << ", " << y << ") = " << expected;
      }
      ++checked;
    }
    EXPECT_GT(checked, 100000);
  }
}

// pow takes two arguments: pairs of the finite inputs, and pairs of a
// moderate base with a moderate exponent, where the precondition holds.
template <typename T, typename Contract>
void checkPow(Contract contract) {
  std::vector<T> xs = finiteInputs<T>();
  std::mt19937_64 random(11);
  using L = std::numeric_limits<T>;
  std::uniform_real_distribution<double> base(-40.0, 40.0), power(-60.0, 60.0), unit(0.0, 2.0), edge(0.97, 1.01);
  int checked = 0;
  for (int i = 0; i < 900000; ++i) {
    T x, y;
    switch (i % 6) {
      case 0: x = xs[random() % xs.size()], y = xs[random() % xs.size()]; break;
      // At the bound on the overflow: just below a power of two, and a power of two below 1.
      case 4: {
        int k = 1 + int(random() % (L::max_exponent - 1));
        x = std::nextafter(std::ldexp(T(1), k), T(0));
        y = T((L::max_exponent - 1) / double(k) * edge(random));
        break;
      }
      case 5: {
        int k = 1 + int(random() % (L::max_exponent - 1));
        x = std::ldexp(T(1), -k);
        y = T(-(L::max_exponent - 1) / double(k) * edge(random));
        break;
      }
      case 1: x = T(base(random)), y = T(power(random)); break;
      case 2: x = T(base(random)), y = T(std::trunc(power(random))); break;
      default: x = T(unit(random)), y = T(power(random) * 15.0); break;
    }
    T expected = std::pow(x, y);
    if constexpr (sizeof(T) == 4) pork_math_test::nextFloat = expected;
    else pork_math_test::nextDouble = expected;
    preconditionHolds = true;
    assumptionsHold = true;
    T r = contract(x, y);
    if (!preconditionHolds) continue;
    ++checked;
    ASSERT_TRUE(assumptionsHold) << "pow(" << x << ", " << y << ") = " << expected << " is excluded by the contract";
    ASSERT_EQ(r, expected) << "pow(" << x << ", " << y << ")";
  }
  EXPECT_GT(checked, 300000);
}

TEST(MathContracts, Pow) {
  checkPow<float>(std__pow__float__float);
  checkPow<double>(std__pow__double__double);
}

TEST(MathContracts, PowPreconditions) {
  auto holds = [](double x, double y) {
    preconditionHolds = true;
    pork_math_test::nextDouble = 0.0;
    std__pow__double__double(x, y);
    return preconditionHolds;
  };
  EXPECT_FALSE(holds(-8.0, 0.5));    // NaN
  EXPECT_FALSE(holds(0.0, -1.0));    // a pole
  EXPECT_FALSE(holds(10.0, 400.0));  // overflows
  EXPECT_FALSE(holds(0.1, -400.0));
  EXPECT_FALSE(holds(1.5, 1100.0));  // finite, outside the sufficient bound
  EXPECT_TRUE(holds(1.5, 1000.0));
  EXPECT_TRUE(holds(-8.0, 3.0));
  EXPECT_TRUE(holds(10.0, 250.0));
  EXPECT_TRUE(holds(1e-300, 5.0));   // underflow is no error
  EXPECT_TRUE(holds(0.0, 2.5));
  // Mixed arguments go through double.
  preconditionHolds = true;
  pork_math_test::nextDouble = 8.0;
  EXPECT_EQ(std__pow__double__int(2.0, 3), 8.0);
  EXPECT_EQ(std__pow__int__int(2, 3), 8.0);
  EXPECT_EQ(std__pow__float__int(2.0f, 3), 8.0);
  EXPECT_TRUE(preconditionHolds);
}

// Exact: the value of libm wherever the precondition holds, and the
// precondition holds exactly where the rounded value fits.
template <typename T, typename R, typename Contract, typename Libm>
void checkLround(Contract contract, Libm libm) {
  std::vector<T> xs = finiteInputs<T>();
  for (T x : {T(0x1p62), T(-0x1p62), T(0x1p63), T(-0x1p63), std::nextafter(T(0x1p63), T(0)),
              std::nextafter(T(-0x1p63), T(0)), std::nextafter(T(-0x1p63), T(-0x1p64)), T(0x1p64),
              std::numeric_limits<T>::infinity(), -std::numeric_limits<T>::infinity(),
              std::numeric_limits<T>::quiet_NaN()})
    xs.push_back(x);
  int checked = 0;
  for (T x : xs) {
    preconditionHolds = true;
    R r = contract(x);
    bool fits = x >= T(-0x1p63) && x < T(0x1p63);
    ASSERT_EQ(preconditionHolds, fits) << x;
    if (!fits) continue;
    ++checked;
    ASSERT_EQ(r, libm(x)) << x;
  }
  EXPECT_GT(checked, 100000);
}

TEST(MathContracts, Lround) {
  checkLround<float, long>(std__lround__float, [](float x) { return std::lround(x); });
  checkLround<double, long>(std__lround__double, [](double x) { return std::lround(x); });
  checkLround<float, long long>(std__llround__float, [](float x) { return std::llround(x); });
  checkLround<double, long long>(std__llround__double, [](double x) { return std::llround(x); });
  EXPECT_EQ(std__lround__int(-7), -7);
  EXPECT_EQ(std__llround__int(7), 7);
}

TEST(MathContracts, Trig) {
  checkRelation<float>("sin", std__sin__float, [](float x) { return std::sin(x); });
  checkRelation<double>("sin", std__sin__double, [](double x) { return std::sin(x); });
  checkRelation<float>("cos", std__cos__float, [](float x) { return std::cos(x); });
  checkRelation<double>("cos", std__cos__double, [](double x) { return std::cos(x); });
  checkRelation<float>("tan", std__tan__float, [](float x) { return std::tan(x); });
  checkRelation<double>("tan", std__tan__double, [](double x) { return std::tan(x); });
  // Near the poles of tan and the zeros of sin and cos, and whole numbers.
  // The double and the float nearest a zero of cos are among them.
  for (int k = -2000; k <= 2001; ++k) {
    const double at = k == 2001 ? std::ldexp(6381956970095103.0, 797) : k * 1.5707963267948966;
    for (double x : {at, std::nextafter(at, -1e300), std::nextafter(at, 1e300), double(k), 0x1.f37c8ap+95}) {
      for (int f = 0; f < 3; ++f) {
        const double expected = f == 0 ? std::sin(x) : f == 1 ? std::cos(x) : std::tan(x);
        pork_math_test::nextDouble = expected;
        preconditionHolds = assumptionsHold = true;
        const double r = f == 0 ? std__sin__double(x) : f == 1 ? std__cos__double(x) : std__tan__double(x);
        ASSERT_TRUE(preconditionHolds && assumptionsHold) << f << " " << x;
        ASSERT_EQ(std::bit_cast<std::uint64_t>(r), std::bit_cast<std::uint64_t>(expected)) << f << " " << x;
        if (std::fabs(x) > std::numeric_limits<float>::max()) continue;
        const float xf = float(x);
        const float expectedF = f == 0 ? std::sin(xf) : f == 1 ? std::cos(xf) : std::tan(xf);
        pork_math_test::nextFloat = expectedF;
        const float rf = f == 0 ? std__sin__float(xf) : f == 1 ? std__cos__float(xf) : std__tan__float(xf);
        ASSERT_TRUE(preconditionHolds && assumptionsHold) << f << " float " << xf;
        ASSERT_EQ(std::bit_cast<std::uint32_t>(rf), std::bit_cast<std::uint32_t>(expectedF)) << f << " float " << xf;
      }
    }
  }
  pork_math_test::nextDouble = 0.5;
  preconditionHolds = assumptionsHold = true;
  EXPECT_EQ(std__cos__int(0), 1.0);
  EXPECT_EQ(std__sin__int(0), 0.0);
  EXPECT_EQ(std__tan__int(3), 0.5);
  EXPECT_TRUE(preconditionHolds && assumptionsHold);
}

TEST(MathContracts, TrigPreconditionRejectsInfinity) {
  const double inf = std::numeric_limits<double>::infinity();
  const float inff = std::numeric_limits<float>::infinity();
  for (int f = 0; f < 6; ++f) {
    preconditionHolds = true;
    switch (f) {
    case 0: std__sin__double(inf); break;
    case 1: std__cos__double(-inf); break;
    case 2: std__tan__double(inf); break;
    case 3: std__sin__float(-inff); break;
    case 4: std__cos__float(inff); break;
    default: std__tan__float(inff); break;
    }
    EXPECT_FALSE(preconditionHolds) << f;
  }
  // A NaN argument is no finding of the contract and is its own result.
  preconditionHolds = true;
  EXPECT_TRUE(std::isnan(std__sin__double(std::numeric_limits<double>::quiet_NaN())));
  EXPECT_TRUE(std::isnan(std__cos__float(std::numeric_limits<float>::quiet_NaN())));
  EXPECT_TRUE(preconditionHolds);
}

// Exakta kontrakt: samma svar som libm för alla indata, också NaN och ±∞.
template <typename T>
std::vector<T> allInputs() {
  std::vector<T> out = finiteInputs<T>();
  using L = std::numeric_limits<T>;
  for (T x : {L::infinity(), -L::infinity(), L::quiet_NaN(), -L::quiet_NaN(), L::signaling_NaN()}) out.push_back(x);
  return out;
}

// Compare representations so the test distinguishes signed zeros and NaN payloads.
template <typename T>
void checkSigns(bool (*signBit)(T), T (*copySign)(T, T)) {
  using U = std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>;
  const T nan = std::bit_cast<T>(std::bit_cast<U>(std::numeric_limits<T>::quiet_NaN()) | U{123});
  auto inputs = allInputs<T>();
  inputs.push_back(nan);
  inputs.push_back(-nan);
  for (T x : inputs) {
    ASSERT_EQ(signBit(x), std::signbit(x)) << x;
    for (T sign : {T{0}, -T{0}, nan, -nan}) {
      ASSERT_EQ(std::bit_cast<U>(copySign(x, sign)), std::bit_cast<U>(std::copysign(x, sign))) << x;
    }
  }
}

TEST(MathContracts, Signs) {
  checkSigns(std__signbit__float, std__copysign__float__float);
  checkSigns(std__signbit__double, std__copysign__double__double);
}

TEST(MathContracts, Classification) {
  for (float x : allInputs<float>()) {
    ASSERT_EQ(std__isfinite__float(x), std::isfinite(x)) << x;
    ASSERT_EQ(std__isnan__float(x), std::isnan(x)) << x;
    ASSERT_EQ(std__isinf__float(x), std::isinf(x)) << x;
  }
  for (double x : allInputs<double>()) {
    ASSERT_EQ(std__isfinite__double(x), std::isfinite(x)) << x;
    ASSERT_EQ(std__isnan__double(x), std::isnan(x)) << x;
    ASSERT_EQ(std__isinf__double(x), std::isinf(x)) << x;
  }
}

TEST(MathContracts, Abs) {
  for (float x : allInputs<float>())
    if (!std::isnan(x)) {
      ASSERT_EQ(std__fabs__float(x), std::fabs(x)) << x;
      ASSERT_EQ(std__abs__float(x), std::abs(x)) << x;
      ASSERT_EQ(std::signbit(std__fabs__float(x)), std::signbit(std::fabs(x))) << x;  // -0.0
    }
  for (double x : allInputs<double>())
    if (!std::isnan(x)) {
      ASSERT_EQ(std__fabs__double(x), std::fabs(x)) << x;
      ASSERT_EQ(std__abs__double(x), std::abs(x)) << x;
      ASSERT_EQ(std::signbit(std__fabs__double(x)), std::signbit(std::fabs(x))) << x;  // -0.0
    }
}

// [numeric.ops.midpoint]: the contract is std::midpoint, for every pair of
// 8-bit values and for the extremes and random pairs of the wider types.
template <typename T>
void expectMidpoint(T (*contract)(T, T)) {
  using L = std::numeric_limits<T>;
  std::vector<T> in = {L::min(), T(L::min() + 1), T(L::min() / 2), T(-1), T(0), T(1), T(2), T(3),
                       T(L::max() / 2),          T(L::max() - 1), L::max()};
  std::mt19937_64 random(7);
  for (int k = 0; k < 2000; ++k) in.push_back(static_cast<T>(random()));
  for (T a : in)
    for (T b : in) ASSERT_EQ(contract(a, b), std::midpoint(a, b)) << +a << " " << +b;
}

TEST(MathContracts, DoubleMidpoint) {
  auto check = [](double a, double b) {
    auto bits = [](double x) { return std::bit_cast<std::uint64_t>(x); };
    ASSERT_EQ(bits(std__midpoint__double__double(a, b)), bits(std::midpoint(a, b))) << a << " " << b;
  };
  using L = std::numeric_limits<double>;
  const double edges[] = {0.0, L::denorm_min(), L::min(), 0.5, 1.0, 0x1p970,
                          L::max() / 2, 0x1p1023, std::nextafter(0x1p1023, L::max()), L::max()};
  for (double a : edges)
    for (double b : edges)
      for (double x : {a, -a})
        for (double y : {b, -b}) check(x, y);
  const auto inputs = finiteInputs<double>();
  for (std::size_t i = 0; i < inputs.size(); ++i) check(inputs[i], inputs[(i + 1) % inputs.size()]);
}

TEST(MathContracts, Midpoint) {
  for (int a = -128; a < 128; ++a)
    for (int b = -128; b < 128; ++b) {
      auto x = static_cast<signed char>(a), y = static_cast<signed char>(b);
      ASSERT_EQ(std__midpoint__signed_char__signed_char(x, y), std::midpoint(x, y)) << a << " " << b;
    }
  for (int a = 0; a < 256; ++a)
    for (int b = 0; b < 256; ++b) {
      auto x = static_cast<unsigned char>(a), y = static_cast<unsigned char>(b);
      ASSERT_EQ(std__midpoint__unsigned_char__unsigned_char(x, y), std::midpoint(x, y)) << a << " " << b;
    }
  expectMidpoint<char>(std__midpoint__char__char);
  expectMidpoint<short>(std__midpoint__short__short);
  expectMidpoint<unsigned short>(std__midpoint__unsigned_short__unsigned_short);
  expectMidpoint<int>(std__midpoint__int__int);
  expectMidpoint<unsigned int>(std__midpoint__unsigned_int__unsigned_int);
  expectMidpoint<long>(std__midpoint__long__long);
  expectMidpoint<unsigned long>(std__midpoint__unsigned_long__unsigned_long);
  expectMidpoint<long long>(std__midpoint__long_long__long_long);
  expectMidpoint<unsigned long long>(std__midpoint__unsigned_long_long__unsigned_long_long);
}

}  // namespace
