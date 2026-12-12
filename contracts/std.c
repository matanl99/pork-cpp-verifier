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
  float r = nondet_float();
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
  double r = nondet_double();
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
  float r = nondet_float();
  __CPROVER_assume(PORK_FINITE_F(r) && r >= 0.0f);
  __CPROVER_assume(x == 0.0f ? r == 0.0f : r > 0.0f);
  __CPROVER_assume(x >= 1.0f ? r <= x : (r >= x && r <= 1.0f));
  return r;
}

double std__sqrt__double(double x) {
  __CPROVER_assert(x >= 0.0, "precondition of 'std::sqrt': x >= 0");
  if (!PORK_FINITE_D(x)) return x;  // Annex F: sqrt(+inf) = +inf
  double r = nondet_double();
  __CPROVER_assume(PORK_FINITE_D(r) && r >= 0.0);
  __CPROVER_assume(x == 0.0 ? r == 0.0 : r > 0.0);
  __CPROVER_assume(x >= 1.0 ? r <= x : (r >= x && r <= 1.0));
  return r;
}

// --- ceil ------------------------------------------------------------------
// Ett heltal r >= x med r - 1 < x. Från 2^23 (float) / 2^52 (double) är alla
// flyttal heltal och ceil(x) == x; där är r - 1 == r, så r == x krävs.

float std__ceil__float(float x) {
  if (!PORK_FINITE_F(x)) return x;  // Annex F: NaN och ±inf ger x
  float r = nondet_float();
  __CPROVER_assume(PORK_FINITE_F(r) && r >= x && (r == x || r - 1.0f < x));
  return r;
}

double std__ceil__double(double x) {
  if (!PORK_FINITE_D(x)) return x;  // Annex F: NaN och ±inf ger x
  double r = nondet_double();
  __CPROVER_assume(PORK_FINITE_D(r) && r >= x && (r == x || r - 1.0 < x));
  return r;
}

// --- floor, trunc, round ---------------------------------------------------
// Relationer som för ceil (inget krav på att r är ett heltal: svagare, alltså
// sunt). r + 1 och r - 1 är exakta där r inte redan är x (|r| < 2^23 / 2^52).
// tests/unit/MathContractsTest.cpp prövar dem mot libm.

float std__floor__float(float x) {
  if (!PORK_FINITE_F(x)) return x;  // Annex F: NaN och ±inf ger x
  float r = nondet_float();
  __CPROVER_assume(PORK_FINITE_F(r) && r <= x && (r == x || r + 1.0f > x));
  return r;
}

double std__floor__double(double x) {
  if (!PORK_FINITE_D(x)) return x;  // Annex F: NaN och ±inf ger x
  double r = nondet_double();
  __CPROVER_assume(PORK_FINITE_D(r) && r <= x && (r == x || r + 1.0 > x));
  return r;
}

// Mot noll: floor för x >= 0, ceil för x < 0.
float std__trunc__float(float x) {
  if (!PORK_FINITE_F(x)) return x;  // Annex F: NaN och ±inf ger x
  float r = nondet_float();
  __CPROVER_assume(PORK_FINITE_F(r));
  __CPROVER_assume(x >= 0.0f ? r >= 0.0f && r <= x && (r == x || r + 1.0f > x)
                             : r <= 0.0f && r >= x && (r == x || r - 1.0f < x));
  return r;
}

double std__trunc__double(double x) {
  if (!PORK_FINITE_D(x)) return x;  // Annex F: NaN och ±inf ger x
  double r = nondet_double();
  __CPROVER_assume(PORK_FINITE_D(r));
  __CPROVER_assume(x >= 0.0 ? r >= 0.0 && r <= x && (r == x || r + 1.0 > x)
                            : r <= 0.0 && r >= x && (r == x || r - 1.0 < x));
  return r;
}

// Närmaste heltal, halvvägs bort från noll: |r - x| <= 0.5, samma tecken.
float std__round__float(float x) {
  if (!PORK_FINITE_F(x)) return x;  // Annex F: NaN och ±inf ger x
  float r = nondet_float();
  // Tecknet först: med samma tecken kan r - x inte svämma över.
  __CPROVER_assume(PORK_FINITE_F(r));
  __CPROVER_assume(x >= 0.0f ? r >= 0.0f : r <= 0.0f);
  __CPROVER_assume(r - x <= 0.5f && x - r <= 0.5f);
  return r;
}

double std__round__double(double x) {
  if (!PORK_FINITE_D(x)) return x;  // Annex F: NaN och ±inf ger x
  double r = nondet_double();
  // Tecknet först: med samma tecken kan r - x inte svämma över.
  __CPROVER_assume(PORK_FINITE_D(r));
  __CPROVER_assume(x >= 0.0 ? r >= 0.0 : r <= 0.0);
  __CPROVER_assume(r - x <= 0.5 && x - r <= 0.5);
  return r;
}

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
