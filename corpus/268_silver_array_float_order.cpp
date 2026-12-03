// SLV-78: a < b (och <=, >, >=) på std::array<T, N> med T ett flyttal. I C++20
// skrivs jämförelsen om till (a <=> b) < 0; för flyttal är <=> en
// partial_ordering ([array.syn], __synth3way): första elementet där
// a[i] <=> b[i] inte är 0 avgör, och är det oordnat (NaN) är alla fyra
// jämförelserna falska (översättningen tar med det, men i Silver uppstår inget
// NaN: indata är ändliga och NaN är ett fynd). -0.0 och 0.0 är lika.
// pork-args: --silver
#include <array>
#include <cassert>
#include <pork/annotations.hpp>

// rules: SLV-78
// expect: silver: assuming
bool less(const std::array<float, 2>& a, const std::array<float, 2>& b) { return a < b; }

// rules: SLV-78
// expect: silver: assuming
bool greater_equal(const std::array<double, 3>& a, const std::array<double, 3>& b) { return a >= b; }

// Lexikografiskt: första olika elementet avgör.
// rules: SLV-78
// expect: silver: assuming
void lexicographic(float x) {
  PORK_PRE(x > 0.0f && x < 100.0f);
  std::array<float, 2> a{1.0f, x};
  std::array<float, 2> b{2.0f, 0.0f};
  assert(a < b);
  assert(!(b <= a));
}

// rules: SLV-78
// expect: stone: not silver: assertion '!(a > b)'
void lexicographic_wrong(float x) {
  PORK_PRE(x > 0.0f && x < 100.0f);
  std::array<float, 2> a{1.0f, x};
  std::array<float, 2> b{1.0f, 0.0f};
  assert(!(a > b));
}

// -0.0 och 0.0 är lika: varken < eller >.
// rules: SLV-78
// expect: silver: assuming
void signed_zero() {
  std::array<float, 1> a{-0.0f};
  std::array<float, 1> b{0.0f};
  assert(!(a < b) && !(a > b) && a <= b && a >= b);
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"less", [] { return less({1.0f, 2.0f}, {1.0f, 3.0f}) ? 0 : 1; }},
    {"greater_equal", [] { return greater_equal({1.0, 2.0, 3.0}, {1.0, 2.0, 3.0}) ? 0 : 1; }},
    {"lexicographic", [] { lexicographic(5.0f); return 0; }},
    {"lexicographic_wrong", [] { lexicographic_wrong(5.0f); return 0; }},
    {"signed_zero", [] { signed_zero(); return 0; }})
#endif
