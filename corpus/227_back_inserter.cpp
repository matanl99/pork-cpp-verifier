// Insert-iteratorer (STN-134): back_inserter(c) håller c självt. En skrivning
// genom iteratorn är push_back på c, som kan flytta allt c äger.
// pork-args: --no-warnings
#include <algorithm>
#include <iterator>
#include <vector>

// --- godtas -------------------------------------------------------------------

// rules: STN-134
// expect: stone: assuming
void squares(const std::vector<int>& v, std::vector<int>& out) {
  std::transform(v.begin(), v.end(), std::back_inserter(out), [](const int x) { return x * x; });
}

// rules: STN-134
// expect: stone: assuming
void append(const std::vector<int>& v, std::vector<int>& out) {
  auto bi = std::back_inserter(out);
  std::copy(v.begin(), v.end(), bi);
}

// --- avvisas ------------------------------------------------------------------

// Lånet tas efter back_inserter men före copy: tidigare räknades skrivningen
// genom iteratorn som en skrivning till elementen, och r dinglade.
// rules: STN-134, STN-62
// expect: not-stone: loans: changes 'out' while 'r' borrows 'out[*]'
int late_ref(const std::vector<int>& v, std::vector<int>& out) {
  auto bi = std::back_inserter(out);
  if (out.empty()) return 0;
  const int& r = out[0];
  std::copy(v.begin(), v.end(), bi);
  return r;
}

// rules: STN-134, STN-62
// expect: not-stone: loans: changes 'out' while 'it' borrows 'out[*]'
int late_iter(const std::vector<int>& v, std::vector<int>& out) {
  auto bi = std::back_inserter(out);
  auto it = out.begin();
  std::copy(v.begin(), v.end(), bi);
  return it == out.end() ? 0 : *it;
}

// rules: STN-134, STN-62
// expect: not-stone: loans: changes 'out' while 'r' borrows 'out[*]'
int inline_ref(const std::vector<int>& v, std::vector<int>& out) {
  if (out.empty()) return 0;
  const int& r = out[0];
  std::copy(v.begin(), v.end(), std::back_inserter(out));
  return r;
}

// Intervallet och målet i samma vektor.
// rules: STN-134, STN-77
// expect: not-stone: loans: operands 'v[*]' and 'v' of the call to 'std::copy' may be the same object and one is changed
void self_append(std::vector<int>& v) { std::copy(v.begin(), v.end(), std::back_inserter(v)); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"squares", [] { std::vector<int> out; squares({2, 3}, out); return out.size() == 2 && out[1] == 9 ? 0 : 1; }},
    {"append", [] { std::vector<int> out{1}; append({2, 3}, out); return out.size() == 3 ? 0 : 1; }},
    {"late_ref", [] { std::vector<int> v(100, 1); std::vector<int> out{5}; return late_ref(v, out) == 5 ? 0 : 1; }},
    {"late_iter", [] { std::vector<int> v(100, 1); std::vector<int> out{5}; return late_iter(v, out) == 5 ? 0 : 1; }},
    {"inline_ref", [] { std::vector<int> v(100, 1); std::vector<int> out{5}; return inline_ref(v, out) == 5 ? 0 : 1; }})
#endif
