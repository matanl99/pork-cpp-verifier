// En std::array-iterator är en pekare (std::array<T, N>::iterator = T*). Den
// får stegas som en iteratorklass (STN-39): ++it, it += n, it + n. Lånen
// följer med; andra pekare har kvar regeln om pekararitmetik.
#include <array>
#include <vector>

using A = std::array<int, 3>;

// --- godtas -------------------------------------------------------------------

// rules: STN-39
// expect: stone: assuming
int sum_loop(A& v) {
  int n = 0;
  for (auto it = v.begin(); it != v.end(); ++it) n += *it;
  return n;
}

// rules: STN-39
// expect: stone: assuming
int const_loop(const A& v) {
  int n = 0;
  for (auto it = v.cbegin(); it != v.cend(); it++) n += *it;
  return n;
}

// rules: STN-39
// expect: stone: assuming
int step_assign(A& v) {
  auto it = v.begin();
  it += 2;
  return *it;
}

// rules: STN-39
// expect: stone: assuming
int step_value(A& v) {
  auto it = v.begin();
  auto j = it + 1;
  return *j;
}

// --- avvisas ------------------------------------------------------------------

// rules: STN-39
// expect: not-stone: pointer arithmetic or ordering: ++
int raw_pointer(const int* p) {
  ++p;
  return *p;
}

// rules: STN-39, STN-112
// expect: not-stone: pointer arithmetic or ordering: ++
int data_pointer(A& v) {
  int* p = v.data();
  ++p;
  return *p;
}

// Lånet följer med genom steget.
// rules: STN-39, STN-62
// expect: not-stone: loans: changes 'w' while 'j' borrows 'w[*][*]' and is used later
int step_dangles(std::vector<A>& w) {
  auto it = w[0].begin();
  auto j = it + 1;
  w.clear();
  return *j;
}

// rules: STN-39, STN-62
// expect: not-stone: loans: 'it' borrows 'a[*]', which goes out of scope at line 78 while 'it' is used at line 79
int step_out_of_scope() {
  A::iterator it = nullptr;
  {
    A a{1, 2, 3};
    it = a.begin();
    ++it;
  }
  return *it;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"sum_loop", [] { A v{1, 2, 3}; return sum_loop(v) == 6 ? 0 : 1; }},
    {"const_loop", [] { const A v{1, 2, 3}; return const_loop(v) == 6 ? 0 : 1; }},
    {"step_assign", [] { A v{1, 2, 3}; return step_assign(v) == 3 ? 0 : 1; }},
    {"step_value", [] { A v{1, 2, 3}; return step_value(v) == 2 ? 0 : 1; }},
    {"step_dangles", [] { std::vector<A> w{A{1, 2, 3}}; return step_dangles(w) == 12345 ? 1 : 0; }},
    {"step_out_of_scope", [] { return step_out_of_scope() == 12345 ? 1 : 0; }})
#endif
