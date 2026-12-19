// pork-args: --silver --vector-bound=4
// SLV-95, SLV-71: konverteringen inne i std::fill (värdet till elementtypen)
// och std::accumulate (summan till startvärdets typ) kontrolleras som andra
// konverteringar i std (2026-12-05). Förut var fill_d2i och acc_d2i silver,
// fast 1e300 till int är odefinierat ([conv.fpint]).
#include <algorithm>
#include <numeric>
#include <pork/annotations.hpp>
#include <string>
#include <vector>

// rules: SLV-95, SLV-71
// expect: stone: not silver: float-to-integer conversion out of range
void fill_d2i(std::vector<int>& v, double x) { std::fill(v.begin(), v.end(), x); }

// rules: SLV-95, SLV-71
// expect: silver: assuming
void fill_guarded(std::vector<int>& v, double x) {
  if (x > -1000.0 && x < 1000.0) std::fill(v.begin(), v.end(), x);
}

// Ett tomt intervall konverterar inget.
// rules: SLV-95, SLV-71
// expect: silver: assuming
void fill_empty(double x) {
  std::vector<int> v;
  std::fill(v.begin(), v.end(), x);
}

// rules: SLV-95, SLV-71
// expect: stone: not silver: floating-point conversion overflow
void fill_narrow(std::vector<float>& v, double x) { std::fill(v.begin(), v.end(), x); }

// rules: SLV-95, SLV-71
// expect: silver: assuming
void fill_widen(std::vector<long>& v, int x) { std::fill(v.begin(), v.end(), x); }

// rules: SLV-95, SLV-71
// expect: stone: not silver: float-to-integer conversion out of range
int acc_d2i(const std::vector<double>& v) { return std::accumulate(v.begin(), v.end(), 0); }

// rules: SLV-95, SLV-71
// expect: silver: assuming
long acc_s2l(const std::vector<short>& v) { return std::accumulate(v.begin(), v.end(), 0L); }

// rules: SLV-95, SLV-71
// expect: silver: assuming
double acc_i2d(const std::vector<int>& v) { return std::accumulate(v.begin(), v.end(), 0.0); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"fill_guarded", [] { std::vector<int> v(3); fill_guarded(v, 2.5); return v[2] == 2 ? 0 : 1; }},
    {"fill_empty", [] { fill_empty(1e300); return 0; }},
    {"fill_widen", [] { std::vector<long> v(2); fill_widen(v, -7); return v[1] == -7 ? 0 : 1; }},
    {"acc_s2l", [] { return acc_s2l({1, -3}) == -2 ? 0 : 1; }},
    {"acc_i2d", [] { return acc_i2d({1, 2}) == 3.0 ? 0 : 1; }})
#endif
