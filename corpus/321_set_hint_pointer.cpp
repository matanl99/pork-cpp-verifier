// Insättning med ledtråd i en mängd av pekare är ingen intervallinsättning
// (granskning av Classify/std 2026-12-04, C7): k är ett element
// (value_type), inte en iterator.
#include <set>
#include <unordered_set>
#include <vector>

// rules: STN-137
// expect: stone: assuming
// loans: ok
void hint(std::set<const int*>& s, const int* k) { s.insert(s.end(), k); }
// rules: STN-137
// expect: stone: assuming
// loans: ok
void hint_unordered(std::unordered_set<const int*>& s, const int* k) { s.insert(s.end(), k); }
// rules: STN-137
// expect: stone: assuming
// loans: ok
void range_in(std::set<const int*>& s, const std::vector<const int*>& v) { s.insert(v.begin(), v.end()); }
// rules: STN-137
// expect: not-stone: loans: the range (first, last) of 'std::set<const int *>::insert' is 'v[*]' to 'w[*]'
// loans: rejected: the range (first, last)
void range_bad(std::set<const int*>& s, const std::vector<const int*>& v, const std::vector<const int*>& w) {
  s.insert(v.begin(), w.end());
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"hint", [] { std::set<const int*> s; int x = 1; hint(s, &x); return s.size() == 1 ? 0 : 1; }},
               {"hint_unordered", [] { std::unordered_set<const int*> s; int x = 1; hint_unordered(s, &x); return s.size() == 1 ? 0 : 1; }},
               {"range_in", [] { std::set<const int*> s; int x = 1; std::vector<const int*> v{&x}; range_in(s, v); return s.size() == 1 ? 0 : 1; }})
#endif
