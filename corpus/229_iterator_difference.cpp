// Differensen mellan två iteratorer eller pekare (STN-136, F-20): bara inom
// samma sekvens. Tidigare var `b.end() - a.begin()` Stone fast `==`, `<` och
// std::distance på samma par underkändes.
// pork-args: --no-warnings
#include <deque>
#include <string>
#include <vector>

// --- godtas -------------------------------------------------------------------

// rules: STN-136
// expect: stone: assuming
int same(const std::vector<int>& a) { return static_cast<int>(a.end() - a.begin()); }

// rules: STN-136
// expect: stone: assuming
int step_back(const std::vector<int>& a) {
  if (a.empty()) return 0;
  return *(a.end() - 1);
}

// --- avvisas ------------------------------------------------------------------

// rules: STN-136
// expect: not-stone: loans: subtracts 'a[*]' from 'b[*]', which are not known to be the same object
int two_vectors(const std::vector<int>& a, const std::vector<int>& b) { return static_cast<int>(b.end() - a.begin()); }

// rules: STN-136
// expect: not-stone: loans: subtracts 'a[*]' from 'b[*]', which are not known to be the same object
int two_named() {
  const std::vector<int> a{1, 2, 3};
  const std::vector<int> b{1, 2, 3};
  const auto i = a.begin();
  const auto j = b.end();
  return static_cast<int>(j - i);
}

// rules: STN-136
// expect: not-stone: loans: subtracts 'a[*]' from 'b[*]', which are not known to be the same object
int two_deques() {
  const std::deque<int> a{1, 2, 3};
  const std::deque<int> b{1, 2, 3};
  return static_cast<int>(b.end() - a.begin());
}

// Pekararitmetik är inte Stone alls; kontrollen i lånemodellen är ett extra skydd.
// rules: STN-136
// expect: not-stone: pointer arithmetic or ordering: -
int two_pointers(const std::vector<int>& a, const std::vector<int>& b) {
  const int* p = a.data();
  const int* q = b.data();
  return static_cast<int>(q - p);
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"same", [] { const std::vector<int> a{1, 2}; return same(a) == 2 ? 0 : 1; }},
    {"step_back", [] { const std::vector<int> a{1, 2}; return step_back(a) == 2 ? 0 : 1; }},
    {"two_vectors", [] { const std::vector<int> a{1, 2}; const std::vector<int> b{3}; return two_vectors(a, b) * 0; }},
    {"two_named", [] { return two_named() * 0; }},
    {"two_deques", [] { return two_deques() * 0; }})
#endif
