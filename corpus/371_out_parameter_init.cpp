// P-30 (STN-17): en lokal utan initierare får sitt värde som T&-argument till
// en egen funktion som skriver hela parametern på varje väg innan den läser
// den. En struct med bara skalära fält (`P p;`) godtas på samma villkor, fält
// för fält. Ingen std-header: körningarna går också under MSan.

struct P {
  int x;
  int y;
  // rules: STN-17
  // expect: stone
  int sum() const { return x + y; }
};

// rules: STN-17
// expect: stone
void set_out(int& out, int v) { out = v; }
// rules: STN-17
// expect: stone
void set_on_one_path(int& out, int v) {
  if (v > 0) out = v;
}
// rules: STN-17
// expect: stone
void read_then_set(int& out, int v) {
  if (out > 0) v = v + 1;
  out = v;
}
// rules: STN-17
// expect: stone
void dead_read_then_set(int& out, int v) {
  // expect-warning: the initialisation of 't' has no effect
  const int t = out;
  (void)t;
  out = v;
}
// rules: STN-17
// expect: stone
void forward(int& out, int v) { set_out(out, v); }
// rules: STN-17
// expect: stone
void choose(int& out, int v) {
  switch (v) {
    case 0:
      out = 1;
      break;
    default:
      out = 2;
  }
}
// rules: STN-17
// expect: stone
void make_p(P& p, int v) {
  p.x = v;
  p.y = v + 1;
}
// rules: STN-17
// expect: stone
void make_x(P& p, int v) { p.x = v; }
// rules: STN-17
// expect: stone
void sum_first(P& p, int v) {
  p.x = v;
  const int s = p.sum();
  p.y = s;
}
// rules: STN-17
// expect: stone
void bump_x(P& p, int v) {
  p.y = v;
  p.x++;
}

// --- godtas

// rules: STN-17
// expect: stone
int out_scalar(int v) {
  int x;
  set_out(x, v);
  return x;
}
// rules: STN-17
// expect: stone
int out_switch(int v) {
  int x;
  choose(x, v);
  return x;
}
// rules: STN-15, STN-17
// expect: stone
int out_struct(int v) {
  P p;
  make_p(p, v);
  return p.y - p.x;
}
// Fälten skrivs ett i taget, före varje läsning.
// rules: STN-15, STN-17
// expect: stone
int fields_by_hand(int v) {
  P p;
  p.x = v;
  p.y = 2;
  return p.sum();
}
// Redan skriven: andra anropet läser x, och det är tillåtet.
// rules: STN-17
// expect: stone
int out_twice(int v) {
  int x;
  set_out(x, v);
  set_out(x, x);
  return x;
}
// Deklarationen i loopen börjar om varje varv.
// rules: STN-15, STN-17
// expect: stone
int out_in_loop(int v) {
  int s = 0;
  for (int i = 0; i < 3; ++i) {
    P p;
    make_p(p, i);
    s += p.x;
  }
  return s + v;
}

// --- underkänns

// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is passed to 'set_on_one_path', which may return without writing all of 'out'
int out_one_path(int v) {
  int x;
  set_on_one_path(x, v);
  return x;
}
// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is passed to 'read_then_set', which reads 'out' before writing it
int out_read_first(int v) {
  int x;
  read_then_set(x, v);
  return x;
}
// En läsning utan verkan läser också ett obestämt värde.
// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is passed to 'dead_read_then_set', which reads 'out' before writing it
int out_dead_read(int v) {
  int x;
  dead_read_then_set(x, v);
  return x;
}
// Vidareskickad: räknas som en läsning (försiktigt).
// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is passed to 'forward', which reads 'out' before writing it
int out_forwarded(int v) {
  int x;
  forward(x, v);
  return x;
}
// rules: STN-15, STN-17
// expect: not-stone: local variable 'p' without initializer is passed to 'make_x', which may return without writing all of 'p'
int out_half(int v) {
  P p;
  make_x(p, v);
  return p.x;
}
// Metoden läser hela p.
// rules: STN-15, STN-17
// expect: not-stone: local variable 'p' without initializer is passed to 'sum_first', which reads 'p' before writing it
int out_method_read(int v) {
  P p;
  sum_first(p, v);
  return p.x;
}
// rules: STN-15, STN-17
// expect: not-stone: local variable 'p' without initializer is passed to 'bump_x', which reads 'p' before writing it
int out_increment(int v) {
  P p;
  bump_x(p, v);
  return p.y;
}
// rules: STN-17
// expect: not-stone: local variable 'x' may be read before it is assigned
int out_in_branch(int v) {
  int x;
  if (v > 0) set_out(x, v);
  return x;
}
// rules: STN-15, STN-17
// expect: not-stone: local variable 'p' is not initialized
int read_before_call(int v) {
  P p;
  const int a = p.x;
  make_p(p, v);
  return a;
}
// rules: STN-15, STN-17
// expect: not-stone: local variable 'p' is not initialized
int one_field_read(int v) {
  P p;
  p.x = v;
  return p.y;
}
// rules: STN-15, STN-17
// expect: not-stone: local variable 'p' is not initialized
int filled_in_first_round(int v) {
  int s = 0;
  P p;
  for (int i = 0; i < 3; ++i) {
    if (i == 0) make_p(p, i);
    s += p.x;
  }
  return s + v;
}

#ifdef PORK_CONSTEXPR
#include <pork/constexpr.hpp>
PORK_CONSTEXPR_CASE("out_scalar", return out_scalar(4) == 4;)
PORK_CONSTEXPR_CASE("out_switch", return out_switch(0) == 1;)
PORK_CONSTEXPR_CASE("out_struct", return out_struct(4) == 1;)
PORK_CONSTEXPR_CASE("fields_by_hand", return fields_by_hand(4) == 6;)
PORK_CONSTEXPR_CASE("out_twice", return out_twice(3) == 3;)
PORK_CONSTEXPR_CASE("out_in_loop", return out_in_loop(1) == 4;)
PORK_CONSTEXPR_CASE("out_one_path", return out_one_path(-1) == 0;)
PORK_CONSTEXPR_CASE("out_read_first", return out_read_first(1) == 1;)
PORK_CONSTEXPR_CASE("out_dead_read", return out_dead_read(1) == 1;)
PORK_CONSTEXPR_CASE("out_half", return out_half(1) == 1;)
PORK_CONSTEXPR_CASE("one_field_read", return one_field_read(1) == 0;)
#endif

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"out_scalar", [] { return out_scalar(4) == 4 ? 0 : 1; }},
    {"out_switch", [] { return out_switch(0) == 1 && out_switch(5) == 2 ? 0 : 1; }},
    {"out_struct", [] { return out_struct(4) == 1 ? 0 : 1; }},
    {"fields_by_hand", [] { return fields_by_hand(4) == 6 ? 0 : 1; }},
    {"out_twice", [] { return out_twice(3) == 3 ? 0 : 1; }},
    {"out_in_loop", [] { return out_in_loop(1) == 4 ? 0 : 1; }})
#endif
