// STN-144: uttrycket i PORK_OLD(e) och PORK_UNCHANGED(e) binds till const T&:
// det är en läsning. En accessor (`s.v[0]` på en icke-const vektor, `access` i
// std.txt) är då en const-läsning som i `s.v[0] == a`, inte en skrivning. Andra
// sidoeffekter i uttrycket avvisas som förut.
// pork-args: --silver
#include <pork/annotations.hpp>
#include <vector>

struct St {
  std::vector<int> v;
  int n = 0;
  // rules: STN-144
  // expect: stone: not silver: arithmetic overflow
  int bump() {
    n = n + 1;
    return n;
  }
};

// rules: STN-144
// expect: silver: assuming
void old_elem(St& s, int a) {
  PORK_PRE(!s.v.empty());
  PORK_POST(void, s.v[0] == a || PORK_OLD(s.v[0]) != a);
  s.v[0] = a;
}

// Elementet skrivs: eftervillkoret håller inte.
// rules: STN-144
// expect: stone: not silver: unchanged value
void unchanged_elem_written(St& s, int a) {
  PORK_PRE(!s.v.empty());
  PORK_UNCHANGED(s.v[0]);
  s.v[0] = a;
}

// rules: STN-144
// expect: silver: assuming
int unchanged_elem(St& s) {
  PORK_PRE(s.v.size() >= 2);
  PORK_UNCHANGED(s.v[0]);
  s.v[1] = 7;
  return s.v[0];
}

// Ett tomt s.v: indexet i kontraktet är utanför.
// rules: STN-144
// expect: stone: not silver: precondition of 'std::vector::operator[]'
void unchanged_elem_empty(St& s, int a) {
  PORK_UNCHANGED(s.v[0]);
  if (!s.v.empty()) s.v[1 % s.v.size()] = a;
}

// rules: STN-144
// expect: not-stone: side effect inside expression: call to 'St::bump' modifies its arguments
void old_of_mutation(St& s) {
  PORK_POST(void, PORK_OLD(s.bump()) > 0);
  s.n = 1;
}

// rules: STN-144
// expect: not-stone: side effect inside expression
void unchanged_of_increment(St& s) { PORK_UNCHANGED(++s.n); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"old_elem", [] { St s{{1, 2}}; old_elem(s, 5); return s.v[0] == 5 ? 0 : 1; }},
    {"unchanged_elem_written", [] { St s{{1}}; unchanged_elem_written(s, 5); return s.v[0] == 5 ? 0 : 1; }},
    {"unchanged_elem", [] { St s{{1, 2}}; return unchanged_elem(s) == 1 ? 0 : 1; }},
    {"unchanged_elem_empty", [] { St s{}; unchanged_elem_empty(s, 3); return 0; }})
#endif
