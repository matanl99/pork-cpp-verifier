// SLV-72: std::pair/std::tuple ur en annan pair/tuple med lika många element
// översätts element för element; varje element konverteras som en implicit
// konvertering (SLV-71). std::tie och std::forward_as_tuple ger tupler av
// referenser, som inte är värdetyper: inte Stone.
// pork-args: --silver
#include <pork/annotations.hpp>
#include <tuple>
#include <utility>

// rules: SLV-72
// expect: silver: assuming
long widen_sum(std::pair<int, int> p) {
  std::pair<long, long> q = p;
  return q.first + q.second;
}

// rules: SLV-72
// expect: silver: assuming
std::pair<long, double> widen(const std::pair<int, float>& p) { return p; }

// rules: SLV-72
// expect: stone: not silver: float-to-integer conversion out of range
int narrow(const std::pair<double, int>& p) {
  std::pair<int, int> q = p;
  return q.first;
}

// rules: SLV-72
// expect: silver: assuming
int narrow_ok(const std::pair<double, int>& p) {
  PORK_PRE(p.first > -100.0 && p.first < 100.0);
  std::pair<int, int> q = p;
  return q.first + 1;
}

// rules: SLV-72
// expect: silver: assuming
long long from_pair(std::pair<int, short> p) {
  std::tuple<long long, int> t = p;
  return std::get<0>(t) + std::get<1>(t);
}

// Källan räknas ut en gång, värdena följer med.
// rules: SLV-72
// expect: silver: assuming
long keeps_values(int a, int b) {
  PORK_PRE(a >= 0 && a < 100 && b >= 0 && b < 100);
  PORK_POST(long r, r == a - b);
  std::pair<int, int> p{a, b};
  std::pair<long, long> q = p;
  return q.first - q.second;
}

// rules: SLV-72
// expect: not-stone
int tie_swap(int a, int b) {
  int x = 0, y = 0;
  std::tie(x, y) = std::pair<int, int>{b, a};
  return x - y;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"widen_sum", [] { return widen_sum({2147483647, 2147483647}) == 4294967294L ? 0 : 1; }},
    {"widen", [] { return widen({3, 0.5f}).second == 0.5 ? 0 : 1; }},
    {"narrow", [] { return narrow({1e20, 0}) == 0 ? 0 : 1; }},
    {"narrow_ok", [] { return narrow_ok({2.5, 0}) == 3 ? 0 : 1; }},
    {"from_pair", [] { return from_pair({7, 3}) == 10 ? 0 : 1; }},
    {"keeps_values", [] { return keeps_values(9, 4) == 5 ? 0 : 1; }},
    {"tie_swap", [] { return tie_swap(1, 2) == 1 ? 0 : 1; }})
#endif
