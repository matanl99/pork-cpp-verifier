// Adressen till en skalär utan initierare (STN-17). clangs analys av
// oinitierade värden räknar `&x` som en möjlig initiering och följer sedan
// inte x. Adressen får därför tas bara där x är tilldelad på varje väg dit.
// pork-args: --no-warnings

// --- avvisas ------------------------------------------------------------------

// rules: STN-17
// expect: not-stone: takes the address of local variable 'x' without initializer before it is assigned
int address_only() {
  int x;
  const int* p = &x;
  return x + (p != nullptr ? 0 : 1);
}

// rules: STN-17
// expect: stone: requires non-null 'p'
void set_if(int* p, bool c) {
  if (c) *p = 1;
}

// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is passed to 'set_if', which may return without writing all of 'p'
int address_argument(bool c) {
  int x;
  set_if(&x, c);
  return x;
}

// Tilldelad bara på en väg.
// rules: STN-17
// expect: not-stone: takes the address of local variable 'x' without initializer before it is assigned
int one_path(bool c) {
  int x;
  if (c) x = 1;
  const int* p = &x;
  return *p;
}

// rules: STN-17
// expect: not-stone: takes the address of local variable 'd' without initializer before it is assigned
double address_double() {
  double d;
  const double* p = &d;
  return *p;
}

// --- godtas -------------------------------------------------------------------

// rules: STN-17
// expect: stone
int assigned_first() {
  int x;
  x = 2;
  const int* p = &x;
  return *p;
}

// rules: STN-17
// expect: stone
int both_paths(bool c) {
  int x;
  if (c) x = 1;
  else x = 2;
  const int* p = &x;
  return *p;
}

// I en loop: tilldelad i varje varv före adressen.
// rules: STN-17
// expect: stone
int in_loop(int n) {
  int s = 0;
  for (int i = 0; i < n; ++i) {
    int x;
    x = i;
    set_if(&x, i > 2);
    s += x;
  }
  return s;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"address_only", [] { return address_only() == 12345 ? 1 : 0; }},
    {"address_argument", [] { return address_argument(false) == 12345 ? 1 : 0; }},
    {"one_path", [] { return one_path(false) == 12345 ? 1 : 0; }},
    {"address_double", [] { return address_double() == 12345.0 ? 1 : 0; }},
    {"assigned_first", [] { return assigned_first() == 2 ? 0 : 1; }},
    {"both_paths", [] { return both_paths(false) == 2 ? 0 : 1; }},
    {"in_loop", [] { return in_loop(5) == 0 + 1 + 2 + 1 + 1 ? 0 : 1; }})
#endif
