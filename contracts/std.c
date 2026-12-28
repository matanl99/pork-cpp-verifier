// Kontrakt för betrodda standardfunktioner i Silver (CBMC).
//
// Namn: det kvalificerade namnet med :: -> __, följt av parametertyperna utan
// const/& (mellanslag -> _): std::hypot(float, float) -> std__hypot__float__float.
// Utan parametrar: __void (read_sensor() -> read_sensor__void).
//
// Ett kontrakt säger vad anroparen får anta om resultatet (__CPROVER_assume)
// och vad anroparen måste uppfylla (__CPROVER_assert med "precondition of").
// Det är antaganden, inte bevis: pork redovisar dem som "assuming".
// Kontrakten granskas själva av CBMC, så undvik aritmetik som kan svämma över.

#include "pork_contracts.h"
#include <string.h>

// IEEE 754 binary32 and binary64. Copy the sign without floating-point
// arithmetic so signed zeros and NaN payloads survive unchanged.
_Bool std__signbit__float(float x) {
  unsigned int bits;
  memcpy(&bits, &x, sizeof bits);
  return bits >> 31;
}
_Bool std__signbit__double(double x) {
  unsigned long long bits;
  memcpy(&bits, &x, sizeof bits);
  return bits >> 63;
}
float std__copysign__float__float(float x, float s) {
  unsigned int bits, sign;
  memcpy(&bits, &x, sizeof bits);
  memcpy(&sign, &s, sizeof sign);
  bits = (bits & 0x7fffffffU) | (sign & 0x80000000U);
  memcpy(&x, &bits, sizeof x);
  return x;
}
double std__copysign__double__double(double x, double s) {
  unsigned long long bits, sign;
  memcpy(&bits, &x, sizeof bits);
  memcpy(&sign, &s, sizeof sign);
  bits = (bits & 0x7fffffffffffffffULL) | (sign & 0x8000000000000000ULL);
  memcpy(&x, &bits, sizeof x);
  return x;
}

// --- Absolutbelopp ---------------------------------------------------------

// 0 - x: fabs(-0.0) är +0.0.
float std__fabs__float(float x) { return x <= 0.0f ? 0.0f - x : x; }
double std__fabs__double(double x) { return x <= 0.0 ? 0.0 - x : x; }
float std__abs__float(float x) { return x <= 0.0f ? 0.0f - x : x; }
double std__abs__double(double x) { return x <= 0.0 ? 0.0 - x : x; }

int std__abs__int(int x) {
  __CPROVER_assert(x != -2147483647 - 1, "precondition of 'std::abs': x != INT_MIN");
  return x < 0 ? -x : x;
}

// --- hypot -----------------------------------------------------------------
// max(|x|, |y|) <= r <= |x| + |y|; r = 0 bara för (0, 0). Om |x| + |y| inte
// ryms kan resultatet svämma över: det räknas som ett fel, som för +.
// Ett antagande om libm (glibc, IEC 60559): varken C++ eller Annex F kräver
// en hypot utan falskt överflöde; `sqrt(x*x + y*y)` ger +inf för 1e200.

float std__hypot__float__float(float x, float y) {
  double ax = x < 0.0f ? -(double)x : (double)x;
  double ay = y < 0.0f ? -(double)y : (double)y;
  __CPROVER_assert(ax + ay <= 0x1.fffffep127, "precondition of 'std::hypot': |x| + |y| does not overflow");
  float r = PORK_NONDET_FINITE_F();
  __CPROVER_assume(PORK_FINITE_F(r));
  __CPROVER_assume((double)r >= ax && (double)r >= ay && (double)r <= ax + ay);
  __CPROVER_assume(ax == 0.0 && ay == 0.0 ? r == 0.0f : r > 0.0f);
  return r;
}

// Kontraktet använder long double, som Eva-passet inte hanterar (inte ens i
// en funktion som inte anropas). För Eva saknas det därför; ett anrop ger en
// saknad kropp, och EvaProver lämnar funktionen till nästa bevisare.
#ifndef __FRAMAC__
double std__hypot__double__double(double x, double y) {
  long double ax = x < 0.0 ? -(long double)x : (long double)x;
  long double ay = y < 0.0 ? -(long double)y : (long double)y;
  __CPROVER_assert(ax + ay <= 0x1.fffffffffffffp1023L, "precondition of 'std::hypot': |x| + |y| does not overflow");
  double r = PORK_NONDET_FINITE_D();
  __CPROVER_assume(PORK_FINITE_D(r));
  __CPROVER_assume((long double)r >= ax && (long double)r >= ay && (long double)r <= ax + ay);
  __CPROVER_assume(ax == 0.0L && ay == 0.0L ? r == 0.0 : r > 0.0);
  return r;
}
#endif

// --- cyl_bessel_j ([sf.cmath.cyl.bessel.j]) ----------------------------------
// libstdc++ throws std::domain_error for nu < 0 or x < 0 (SLV-43: the
// proof shows it is not thrown) and gives NaN for a NaN argument. For finite
// nu >= 0 and x >= 0 the value is finite (|J_nu(x)| <= 1); nothing more is
// assumed. libstdc++'s std::runtime_error for a continued fraction that does
// not converge (__bessel_jn, only for 2 <= x <= 1000) is assumed not to
// happen, as the rest of what the library computes.

double std__cyl_bessel_j__double__double(double nu, double x) {
  __CPROVER_assert(!(nu < 0.0 || x < 0.0), "std::cyl_bessel_j throws std::domain_error: nu < 0 or x < 0");
  double r = nondet_double();
  if (nu != nu || x != x) __CPROVER_assume(r != r);
  else if (PORK_FINITE_D(nu) && PORK_FINITE_D(x)) __CPROVER_assume(PORK_FINITE_D(r));
  return r;
}

float std__cyl_bessel_jf__float__float(float nu, float x) {
  __CPROVER_assert(!(nu < 0.0f || x < 0.0f), "std::cyl_bessel_j throws std::domain_error: nu < 0 or x < 0");
  float r = nondet_float();
  if (nu != nu || x != x) __CPROVER_assume(r != r);
  else if (PORK_FINITE_F(nu) && PORK_FINITE_F(x)) __CPROVER_assume(PORK_FINITE_F(r));
  return r;
}

// --- sqrt ------------------------------------------------------------------

float std__sqrt__float(float x) {
  __CPROVER_assert(x >= 0.0f, "precondition of 'std::sqrt': x >= 0");
  if (!PORK_FINITE_F(x)) return x;  // Annex F: sqrt(+inf) = +inf
  float r = PORK_NONDET_FINITE_F();
  __CPROVER_assume(PORK_FINITE_F(r) && r >= 0.0f);
  __CPROVER_assume(x == 0.0f ? r == 0.0f : r > 0.0f);
  __CPROVER_assume(x >= 1.0f ? r <= x : (r >= x && r <= 1.0f));
  return r;
}

double std__sqrt__double(double x) {
  __CPROVER_assert(x >= 0.0, "precondition of 'std::sqrt': x >= 0");
  if (!PORK_FINITE_D(x)) return x;  // Annex F: sqrt(+inf) = +inf
  double r = PORK_NONDET_FINITE_D();
  __CPROVER_assume(PORK_FINITE_D(r) && r >= 0.0);
  __CPROVER_assume(x == 0.0 ? r == 0.0 : r > 0.0);
  __CPROVER_assume(x >= 1.0 ? r <= x : (r >= x && r <= 1.0));
  return r;
}

// --- pow -------------------------------------------------------------------
// For finite arguments. A NaN result and a pole are preconditions: x >= 0
// or y a whole number, and x != 0 or y > 0. So is an overflow, as for *,
// by a bound that is sufficient and not exact: with e = floor(log2 |x|),
// |x|^y < 2^(y * (e + 1)) for |x| >= 1 and y > 0, and |x|^y <= 2^(y * e)
// for |x| < 1 and y < 0, so the exponent of two is required to be at most
// 1023 (127 for float). pow(1.5, 1100) is finite and outside the bound.
// The result is finite, 1 for y == 0 or x == 1, zero for x == 0, at least
// 1 in magnitude when |x| >= 1 and y > 0 or |x| < 1 and y < 0, at most 1
// otherwise, and not negative for x > 0. An underflow is not an error.
// An assumption about libm (glibc): the result is on the right side of 1.
// With an argument that is not finite nothing is assumed of the result.

int pork_pow_exponent_d(double ax) {  // floor(log2 ax) for a normal ax > 0; a lower bound for a subnormal
  unsigned long long bits;
  memcpy(&bits, &ax, sizeof bits);
  int biased = (int)((bits >> 52) & 0x7ffULL);
  return biased == 0 ? -1074 : biased - 1023;
}

int pork_pow_exponent_f(float ax) {
  unsigned int bits;
  memcpy(&bits, &ax, sizeof bits);
  int biased = (int)((bits >> 23) & 0xffU);
  return biased == 0 ? -149 : biased - 127;
}

double pork_pow_d(double x, double y) {
  if (!PORK_FINITE_D(x) || !PORK_FINITE_D(y)) return nondet_double();
  if (y == 0.0 || x == 1.0) return 1.0;
  double ax = x < 0.0 ? 0.0 - x : x;
  _Bool whole = y >= 0x1p53 || y <= -0x1p53 || (double)(long long)y == y;
  __CPROVER_assert(x >= 0.0 || whole, "precondition of 'std::pow': x >= 0 or y is a whole number");
  __CPROVER_assert(x != 0.0 || y > 0.0, "precondition of 'std::pow': x != 0 or y > 0");
  double r = PORK_NONDET_FINITE_D();
  __CPROVER_assume(PORK_FINITE_D(r));
  if (ax == 0.0) {
    __CPROVER_assume(r == 0.0);
    return r;
  }
  int e = pork_pow_exponent_d(ax);
  if (ax >= 1.0 && y > 0.0)
    __CPROVER_assert(y <= 1023.0 / (double)(e + 1),
                     "precondition of 'std::pow': no overflow: y * (floor(log2 |x|) + 1) <= 1023");
  if (ax < 1.0 && y < 0.0)
    __CPROVER_assert(0.0 - y <= 1023.0 / (double)(0 - e),
                     "precondition of 'std::pow': no overflow: y * floor(log2 |x|) <= 1023");
  if ((ax >= 1.0) == (y > 0.0)) __CPROVER_assume(r >= 1.0 || r <= -1.0);
  else __CPROVER_assume(r <= 1.0 && r >= -1.0);
  if (x > 0.0) __CPROVER_assume(r >= 0.0);
  return r;
}

float pork_pow_f(float x, float y) {
  if (!PORK_FINITE_F(x) || !PORK_FINITE_F(y)) return nondet_float();
  if (y == 0.0f || x == 1.0f) return 1.0f;
  float ax = x < 0.0f ? 0.0f - x : x;
  _Bool whole = y >= 0x1p24f || y <= -0x1p24f || (float)(int)y == y;
  __CPROVER_assert(x >= 0.0f || whole, "precondition of 'std::pow': x >= 0 or y is a whole number");
  __CPROVER_assert(x != 0.0f || y > 0.0f, "precondition of 'std::pow': x != 0 or y > 0");
  float r = PORK_NONDET_FINITE_F();
  __CPROVER_assume(PORK_FINITE_F(r));
  if (ax == 0.0f) {
    __CPROVER_assume(r == 0.0f);
    return r;
  }
  int e = pork_pow_exponent_f(ax);
  if (ax >= 1.0f && y > 0.0f)
    __CPROVER_assert(y <= 127.0f / (float)(e + 1),
                     "precondition of 'std::pow': no overflow: y * (floor(log2 |x|) + 1) <= 127");
  if (ax < 1.0f && y < 0.0f)
    __CPROVER_assert(0.0f - y <= 127.0f / (float)(0 - e),
                     "precondition of 'std::pow': no overflow: y * floor(log2 |x|) <= 127");
  if ((ax >= 1.0f) == (y > 0.0f)) __CPROVER_assume(r >= 1.0f || r <= -1.0f);
  else __CPROVER_assume(r <= 1.0f && r >= -1.0f);
  if (x > 0.0f) __CPROVER_assume(r >= 0.0f);
  return r;
}

// An argument of another arithmetic type is converted to double
// ([cmath.syn]); float with float stays float.
double std__pow__double__double(double x, double y) { return pork_pow_d(x, y); }
float std__pow__float__float(float x, float y) { return pork_pow_f(x, y); }
double std__pow__double__float(double x, float y) { return pork_pow_d(x, (double)y); }
double std__pow__float__double(float x, double y) { return pork_pow_d((double)x, y); }
double std__pow__double__int(double x, int y) { return pork_pow_d(x, (double)y); }
double std__pow__int__double(int x, double y) { return pork_pow_d((double)x, y); }
double std__pow__float__int(float x, int y) { return pork_pow_d((double)x, (double)y); }
double std__pow__int__float(int x, float y) { return pork_pow_d((double)x, (double)y); }
double std__pow__int__int(int x, int y) { return pork_pow_d((double)x, (double)y); }

// --- ceil ------------------------------------------------------------------
// Ett heltal r >= x med r - 1 < x. Från 2^23 (float) / 2^52 (double) är alla
// flyttal heltal och ceil(x) == x; där är r - 1 == r, så r == x krävs.

float std__ceil__float(float x) {
  if (!PORK_FINITE_F(x)) return x;  // Annex F: NaN och ±inf ger x
  float r = PORK_NONDET_FINITE_F();
  __CPROVER_assume(PORK_FINITE_F(r) && r >= x && (r == x || r - 1.0f < x));
  return r;
}

double std__ceil__double(double x) {
  if (!PORK_FINITE_D(x)) return x;  // Annex F: NaN och ±inf ger x
  double r = PORK_NONDET_FINITE_D();
  __CPROVER_assume(PORK_FINITE_D(r) && r >= x && (r == x || r - 1.0 < x));
  return r;
}

// --- floor, trunc, round ---------------------------------------------------
// Relationer som för ceil (inget krav på att r är ett heltal: svagare, alltså
// sunt). r + 1 och r - 1 är exakta där r inte redan är x (|r| < 2^23 / 2^52).
// tests/unit/MathContractsTest.cpp prövar dem mot libm.

float std__floor__float(float x) {
  if (!PORK_FINITE_F(x)) return x;  // Annex F: NaN och ±inf ger x
  float r = PORK_NONDET_FINITE_F();
  __CPROVER_assume(PORK_FINITE_F(r) && r <= x && (r == x || r + 1.0f > x));
  return r;
}

double std__floor__double(double x) {
  if (!PORK_FINITE_D(x)) return x;  // Annex F: NaN och ±inf ger x
  double r = PORK_NONDET_FINITE_D();
  __CPROVER_assume(PORK_FINITE_D(r) && r <= x && (r == x || r + 1.0 > x));
  return r;
}

// Mot noll: floor för x >= 0, ceil för x < 0.
float std__trunc__float(float x) {
  if (!PORK_FINITE_F(x)) return x;  // Annex F: NaN och ±inf ger x
  float r = PORK_NONDET_FINITE_F();
  __CPROVER_assume(PORK_FINITE_F(r));
  __CPROVER_assume(x >= 0.0f ? r >= 0.0f && r <= x && (r == x || r + 1.0f > x)
                             : r <= 0.0f && r >= x && (r == x || r - 1.0f < x));
  return r;
}

double std__trunc__double(double x) {
  if (!PORK_FINITE_D(x)) return x;  // Annex F: NaN och ±inf ger x
  double r = PORK_NONDET_FINITE_D();
  __CPROVER_assume(PORK_FINITE_D(r));
  __CPROVER_assume(x >= 0.0 ? r >= 0.0 && r <= x && (r == x || r + 1.0 > x)
                            : r <= 0.0 && r >= x && (r == x || r - 1.0 < x));
  return r;
}

// Närmaste heltal, halvvägs bort från noll: |r - x| <= 0.5, samma tecken.
float std__round__float(float x) {
  if (!PORK_FINITE_F(x)) return x;  // Annex F: NaN och ±inf ger x
  float r = PORK_NONDET_FINITE_F();
  // Tecknet först: med samma tecken kan r - x inte svämma över.
  __CPROVER_assume(PORK_FINITE_F(r));
  __CPROVER_assume(x >= 0.0f ? r >= 0.0f : r <= 0.0f);
  __CPROVER_assume(r - x <= 0.5f && x - r <= 0.5f);
  return r;
}

double std__round__double(double x) {
  if (!PORK_FINITE_D(x)) return x;  // Annex F: NaN och ±inf ger x
  double r = PORK_NONDET_FINITE_D();
  // Tecknet först: med samma tecken kan r - x inte svämma över.
  __CPROVER_assume(PORK_FINITE_D(r));
  __CPROVER_assume(x >= 0.0 ? r >= 0.0 : r <= 0.0);
  __CPROVER_assume(r - x <= 0.5 && x - r <= 0.5);
  return r;
}

// --- lround, llround (exact) ------------------------------------------------
// The nearest whole number, halfway away from zero, as an integer. A NaN,
// an infinity and a value that rounds outside the type have an unspecified
// result ([c.math], C 7.12.9.7): a precondition. x - trunc(x) is exact.

#define PORK_LROUND(R, NAME, FN, T, HALF, FITS)                                        \
  R FN(T x) {                                                                          \
    __CPROVER_assert(x >= -0x1p63 && x < 0x1p63,                                       \
                     "precondition of '" NAME "': the rounded value fits in " FITS);   \
    if (!(x >= -0x1p63 && x < 0x1p63)) return (R)nondet_long();                        \
    R t = (R)x;                                                                        \
    T rest = x - (T)t;                                                                 \
    return rest >= HALF ? t + 1 : rest <= -HALF ? t - 1 : t;                           \
  }

PORK_LROUND(long, "std::lround", std__lround__float, float, 0.5f, "long")
PORK_LROUND(long, "std::lround", std__lround__double, double, 0.5, "long")
PORK_LROUND(long long, "std::llround", std__llround__float, float, 0.5f, "long long")
PORK_LROUND(long long, "std::llround", std__llround__double, double, 0.5, "long long")
// A whole number is converted to double ([cmath.syn]) and is its own value.
long std__lround__int(int x) { return x; }
long long std__llround__int(int x) { return x; }

// --- sin, cos, tan -----------------------------------------------------------
// Relations for a finite argument. The result is finite, and sin and cos
// lie in [-1, 1]. sin and tan of a zero are that zero and cos of a zero is
// 1. No float or double is a multiple of pi/2 other than zero, so sin and
// tan of another argument are not zero, cos is never zero, and tan does not
// overflow: the nearest a double comes to a zero of cos gives |cos x| about
// 0x1.15p-61 (x = 6381956970095103 * 2^797) and a float 0x1.bcp-30
// (x = 0x1.f37c8ap+95). SMALL and LARGE bound cos from below and tan from
// above with a factor of two to spare. An infinity gives a NaN (C F.10.1):
// a precondition. A NaN argument is its own result.

#define PORK_TRIG(T, N, FINITE, NONDET, FREE, ISINF, ONE, SMALL, LARGE)                         \
  T std__sin__##N(T x) {                                                                        \
    __CPROVER_assert(!ISINF(x), "precondition of 'std::sin': x is not an infinity");            \
    if (ISINF(x)) return FREE();                                                                \
    if (!FINITE(x) || x == 0) return x;                                                         \
    T r = NONDET();                                                                             \
    __CPROVER_assume(FINITE(r) && r >= -ONE && r <= ONE && r != 0);                             \
    return r;                                                                                   \
  }                                                                                             \
  T std__cos__##N(T x) {                                                                        \
    __CPROVER_assert(!ISINF(x), "precondition of 'std::cos': x is not an infinity");            \
    if (ISINF(x)) return FREE();                                                                \
    if (!FINITE(x)) return x;                                                                   \
    if (x == 0) return ONE;                                                                     \
    T r = NONDET();                                                                             \
    __CPROVER_assume(FINITE(r) && r >= -ONE && r <= ONE && (r >= SMALL || r <= -SMALL));        \
    return r;                                                                                   \
  }                                                                                             \
  T std__tan__##N(T x) {                                                                        \
    __CPROVER_assert(!ISINF(x), "precondition of 'std::tan': x is not an infinity");            \
    if (ISINF(x)) return FREE();                                                                \
    if (!FINITE(x) || x == 0) return x;                                                         \
    T r = NONDET();                                                                             \
    __CPROVER_assume(FINITE(r) && r >= -LARGE && r <= LARGE && r != 0);                         \
    return r;                                                                                   \
  }

PORK_TRIG(float, float, PORK_FINITE_F, PORK_NONDET_FINITE_F, nondet_float, __CPROVER_isinff, 1.0f, 0x1p-31f,
          0x1p31f)
PORK_TRIG(double, double, PORK_FINITE_D, PORK_NONDET_FINITE_D, nondet_double, __CPROVER_isinfd, 1.0, 0x1p-62,
          0x1p62)
// A whole number is converted to double ([cmath.syn]).
double std__sin__int(int x) { return std__sin__double((double)x); }
double std__cos__int(int x) { return std__cos__double((double)x); }
double std__tan__int(int x) { return std__tan__double((double)x); }

// --- isfinite, isnan, isinf (exakta) -------------------------------------------

_Bool std__isfinite__float(float x) { return PORK_FINITE_F(x); }
_Bool std__isfinite__double(double x) { return PORK_FINITE_D(x); }
_Bool std__isnan__float(float x) { return __CPROVER_isnanf(x); }
_Bool std__isnan__double(double x) { return __CPROVER_isnand(x); }
_Bool std__isinf__float(float x) { return __CPROVER_isinff(x); }
_Bool std__isinf__double(double x) { return __CPROVER_isinfd(x); }

// --- clamp, min, max (exakta; flyttal utan NaN) ------------------------------------------------

#define PORK_CLAMP(T, N)                                                          \
  T std__clamp__##N##__##N##__##N(T v, T lo, T hi) {                              \
    __CPROVER_assert(!(hi < lo), "precondition of 'std::clamp': !(hi < lo)");     \
    return v < lo ? lo : hi < v ? hi : v;                                         \
  }                                                                               \
  T std__min__##N##__##N(T a, T b) { return b < a ? b : a; }                      \
  T std__max__##N##__##N(T a, T b) { return a < b ? b : a; }

// Flyttal: NaN är ingen strikt svag ordning ([alg.sorting]): odefinierat.
#define PORK_CLAMP_FLOAT(T, N)                                                            \
  T std__clamp__##N##__##N##__##N(T v, T lo, T hi) {                                      \
    __CPROVER_assert(v == v && lo == lo && hi == hi, "precondition of 'std::clamp': no NaN"); \
    __CPROVER_assert(!(hi < lo), "precondition of 'std::clamp': !(hi < lo)");             \
    return v < lo ? lo : hi < v ? hi : v;                                                 \
  }                                                                                       \
  T std__min__##N##__##N(T a, T b) {                                                      \
    __CPROVER_assert(a == a && b == b, "precondition of 'std::min': no NaN");             \
    return b < a ? b : a;                                                                 \
  }                                                                                       \
  T std__max__##N##__##N(T a, T b) {                                                      \
    __CPROVER_assert(a == a && b == b, "precondition of 'std::max': no NaN");             \
    return a < b ? b : a;                                                                 \
  }

PORK_CLAMP_FLOAT(float, float)
PORK_CLAMP_FLOAT(double, double)
PORK_CLAMP(int, int)
PORK_CLAMP(long, long)
PORK_CLAMP(unsigned long, unsigned_long)
PORK_CLAMP(long long, long_long)
PORK_CLAMP(unsigned long long, unsigned_long_long)
PORK_CLAMP(unsigned int, unsigned_int)
PORK_CLAMP(short, short)
PORK_CLAMP(unsigned short, unsigned_short)
PORK_CLAMP(char, char)
PORK_CLAMP(signed char, signed_char)
PORK_CLAMP(unsigned char, unsigned_char)

// --- midpoint of integers ([numeric.ops.midpoint]) ---------------------------
// Half the sum, rounded towards a when it is odd; no precondition. Exact and
// without arithmetic that wraps: the halves are summed, then the two
// remainders (each -1, 0 or 1) decide the last step. The pointer overload uses
// the array position model.

#define PORK_MIDPOINT(T, N)                                                    \
  T std__midpoint__##N##__##N(T a, T b) {                                      \
    T q = a / 2 + b / 2;                                                       \
    int r = (int)(a % 2) + (int)(b % 2);                                       \
    if (r == 2) return q + 1;                                                  \
    if (r == -2) return q - 1;                                                 \
    if (r == 1) return a < b ? q : q + 1;                                      \
    if (r == -1) return a < b ? q - 1 : q;                                     \
    return q;                                                                  \
  }

PORK_MIDPOINT(int, int)
PORK_MIDPOINT(long, long)
PORK_MIDPOINT(unsigned long, unsigned_long)
PORK_MIDPOINT(long long, long_long)
PORK_MIDPOINT(unsigned long long, unsigned_long_long)
PORK_MIDPOINT(unsigned int, unsigned_int)
PORK_MIDPOINT(short, short)
PORK_MIDPOINT(unsigned short, unsigned_short)
PORK_MIDPOINT(char, char)
PORK_MIDPOINT(signed char, signed_char)
PORK_MIDPOINT(unsigned char, unsigned_char)

// [numeric.ops.midpoint]: finite binary64 operands. Add first when
// the sum cannot overflow. Otherwise at least one exponent is 1023.
// A term below one then cannot affect rounding, even at the boundary
// of a binade. All remaining halvings are exact.
double std__midpoint__double__double(double a, double b) {
  double x = a < 0 ? -a : a;
  double y = b < 0 ? -b : b;
  if (x < 0x1p1023 && y < 0x1p1023) return (a + b) * 0.5;
  if (x < 1.0) return b * 0.5;
  if (y < 1.0) return a * 0.5;
  return a * 0.5 + b * 0.5;
}

// --- <bit>: popcount, countl_zero, countr_zero, countl_one, countr_one, ----
// bit_width, has_single_bit, bit_floor, bit_ceil, rotl, rotr ([bit])
// Exact, without loops or builtins, and without arithmetic that wraps (the
// contracts are checked too): the value is widened to unsigned long long.
// bit_ceil's result must be representable in T ([bit.pow.two]/5).

static int pork_popcount64(unsigned long long v) {
  v = v - ((v >> 1) & 0x5555555555555555ull);
  v = (v & 0x3333333333333333ull) + ((v >> 2) & 0x3333333333333333ull);
  v = (v + (v >> 4)) & 0x0f0f0f0f0f0f0f0full;
  v = v + (v >> 8);
  v = v + (v >> 16);
  v = v + (v >> 32);
  return (int)(v & 0x7f);
}

static int pork_bit_width64(unsigned long long v) {
  if (v == 0) return 0;
  int n = 1;
  if (v >> 32) { n += 32; v >>= 32; }
  if (v >> 16) { n += 16; v >>= 16; }
  if (v >> 8) { n += 8; v >>= 8; }
  if (v >> 4) { n += 4; v >>= 4; }
  if (v >> 2) { n += 2; v >>= 2; }
  if (v >> 1) n += 1;
  return n;
}

// The number of zero bits below the lowest one bit; w for 0.
static int pork_countr_zero64(unsigned long long v, int w) {
  if (v == 0) return w;
  return pork_popcount64((v & (~v + 1ull)) - 1ull);
}

// r = s mod w as [bit.rot] says, in 0 .. w-1, for a left rotation.
static int pork_rotation(int s, int w) {
  int r = s % w;
  return r < 0 ? r + w : r;
}

#define PORK_BIT(T, N)                                                                         \
  int std__popcount__##N(T x) { return pork_popcount64((unsigned long long)x); }               \
  int std__bit_width__##N(T x) { return pork_bit_width64((unsigned long long)x); }             \
  int std__countl_zero__##N(T x) {                                                             \
    return (int)(sizeof(T) * 8) - pork_bit_width64((unsigned long long)x);                     \
  }                                                                                            \
  int std__countr_zero__##N(T x) {                                                             \
    return pork_countr_zero64((unsigned long long)x, (int)(sizeof(T) * 8));                    \
  }                                                                                            \
  int std__countl_one__##N(T x) {                                                              \
    return (int)(sizeof(T) * 8) - pork_bit_width64((unsigned long long)(T)~x);                 \
  }                                                                                            \
  int std__countr_one__##N(T x) {                                                              \
    return pork_countr_zero64((unsigned long long)(T)~x, (int)(sizeof(T) * 8));                \
  }                                                                                            \
  _Bool std__has_single_bit__##N(T x) { return pork_popcount64((unsigned long long)x) == 1; }  \
  T std__bit_floor__##N(T x) {                                                                 \
    if (x == 0) return 0;                                                                      \
    return (T)(1ull << (pork_bit_width64((unsigned long long)x) - 1));                         \
  }                                                                                            \
  T std__bit_ceil__##N(T x) {                                                                  \
    if (x <= 1) return 1;                                                                      \
    int k = pork_bit_width64((unsigned long long)x - 1ull);                                    \
    __CPROVER_assert(k < (int)(sizeof(T) * 8),                                                 \
                     "precondition of 'std::bit_ceil': the result is representable in its type"); \
    return (T)(1ull << k);                                                                     \
  }                                                                                            \
  T std__rotl__##N##__int(T x, int s) {                                                        \
    int w = (int)(sizeof(T) * 8), r = pork_rotation(s, w);                                     \
    unsigned long long v = (unsigned long long)x;                                              \
    if (r == 0) return x;                                                                      \
    unsigned long long low = v & ((~0ull >> (64 - w)) >> r);                                   \
    return (T)((low << r) | (v >> (w - r)));                                                   \
  }                                                                                            \
  T std__rotr__##N##__int(T x, int s) {                                                        \
    int w = (int)(sizeof(T) * 8), r = pork_rotation(s, w);                                     \
    return r == 0 ? x : std__rotl__##N##__int(x, w - r);                                       \
  }

PORK_BIT(unsigned char, unsigned_char)
PORK_BIT(unsigned short, unsigned_short)
PORK_BIT(unsigned int, unsigned_int)
PORK_BIT(unsigned long, unsigned_long)
PORK_BIT(unsigned long long, unsigned_long_long)

// --- <cctype>: tolower, toupper ---------------------------------------
// C 7.4/1: the argument is EOF or representable as unsigned char, otherwise
// the behaviour is undefined. The result depends on the locale, so it is not
// a table: EOF for EOF, otherwise some value in the unsigned char range
// (C 7.4.2: the argument itself or its counterpart, both such values).
// EOF is -1 in glibc.
int std__tolower__int(int c) {
  __CPROVER_assert(c == -1 || (c >= 0 && c <= 255),
                   "precondition of 'std::tolower': the argument is EOF or an unsigned char");
  if (c == -1) return -1;
  int r = nondet_int();
  __CPROVER_assume(r >= 0 && r <= 255);
  return r;
}
int std__toupper__int(int c) {
  __CPROVER_assert(c == -1 || (c >= 0 && c <= 255),
                   "precondition of 'std::toupper': the argument is EOF or an unsigned char");
  if (c == -1) return -1;
  int r = nondet_int();
  __CPROVER_assume(r >= 0 && r <= 255);
  return r;
}

// C 7.4. Classification depends on the locale. A match may
// return any nonzero int, including a bit mask.
int std__isspace__int(int c) {
  __CPROVER_assert(c == -1 || (c >= 0 && c <= 255),
                   "precondition of 'std::isspace': the argument is EOF or an unsigned char");
  return c == -1 ? 0 : nondet_int();
}
int std__isalpha__int(int c) {
  __CPROVER_assert(c == -1 || (c >= 0 && c <= 255),
                   "precondition of 'std::isalpha': the argument is EOF or an unsigned char");
  return c == -1 ? 0 : nondet_int();
}
int std__isdigit__int(int c) {
  __CPROVER_assert(c == -1 || (c >= 0 && c <= 255),
                   "precondition of 'std::isdigit': the argument is EOF or an unsigned char");
  return c == -1 ? 0 : nondet_int();
}
int std__isxdigit__int(int c) {
  __CPROVER_assert(c == -1 || (c >= 0 && c <= 255),
                   "precondition of 'std::isxdigit': the argument is EOF or an unsigned char");
  return c == -1 ? 0 : nondet_int();
}
