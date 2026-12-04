// pork-args: --silver
// SLV-95: algoritmer som skriver eller tar ett delintervall (P-29 i
// testsamlingen, 2026-12-04).
#include <algorithm>
#include <numeric>
#include <pork/annotations.hpp>
#include <vector>

// rules: SLV-95
// expect: stone: not silver: precondition of 'std::vector::iterator::operator+'
void past_end(std::vector<int>& v) {
  if (v.empty()) return;
  std::copy(v.begin() + 2, v.end(), v.begin());
}
// rules: SLV-95
// expect: silver: assuming
void past_end_ok(std::vector<int>& v) {
  if (v.size() < 2) return;
  std::copy(v.begin() + 2, v.end(), v.begin());
}
// rules: SLV-95
// expect: stone: not silver: precondition of 'std::copy': the destination holds [first, last)
void dest_small(const std::vector<int>& a, std::vector<int>& b) { std::copy(a.begin(), a.end(), b.begin()); }
// rules: SLV-95
// expect: silver: assuming
void fill_all(std::vector<int>& v) { std::fill(v.begin(), v.end(), 7); }
// rules: SLV-95
// expect: silver: assuming
bool reversed(std::vector<int>& v) {
  PORK_PRE(v.size() == 3 && v[0] == 1 && v[2] == 3);
  std::reverse(v.begin(), v.end());
  return v[0] == 3 && v[2] == 1;
}
// rules: SLV-95
// expect: silver: assuming
bool sorted_after(std::vector<int>& v) {
  std::sort(v.begin(), v.end());
  return v.size() < 2 || v[0] <= v[1];
}
// rules: SLV-95
// expect: silver: assuming
bool ranges_sorted(std::vector<int>& v) {
  std::ranges::sort(v);
  return v.size() < 3 || v[1] <= v[2];
}
// rules: SLV-95
// expect: stone: not silver: arithmetic overflow
int sum_any(const std::vector<int>& v) { return std::accumulate(v.begin(), v.end(), 0); }
// rules: SLV-95
// expect: silver: assuming
long sum_small(const std::vector<signed char>& v) { return std::accumulate(v.begin(), v.end(), 0L); }
