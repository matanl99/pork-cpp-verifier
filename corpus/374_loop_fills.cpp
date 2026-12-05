// P-30 b (STN-17, STN-75): en loop med konstanta gränser går minst ett varv.
// En skalär som den tilldelar överst i kroppen är tilldelad efter loopen; en
// array som `a[i] = e` fyller från 0 till N är helt skriven. Ingen std-header:
// körningarna går också under MSan.

// rules: STN-17, STN-75
// expect: stone
void fill3(int (&a)[3], int v) {
  for (int i = 0; i < 3; ++i) a[i] = v + i;
}
// rules: STN-17, STN-75
// expect: stone
void fill_then_return(int (&a)[3], int v) {
  if (v > 0) return;
  for (int i = 0; i < 3; ++i) a[i] = v;
}
// rules: STN-17, STN-75
// expect: stone
void fill_two(int (&a)[3]) {
  a[0] = 1;
  a[1] = 2;
}

// --- godtas

// rules: STN-17, STN-75
// expect: stone
int loop_fill(int v) {
  int a[4];
  for (int i = 0; i < 4; ++i) a[i] = v + i;
  return a[3];
}
// rules: STN-17, STN-75
// expect: stone
int loop_fill_le(int v) {
  int a[4];
  for (int i = 0; i <= 3; i++) {
    a[i] = v * i;
  }
  return a[3] + a[0];
}
// rules: STN-17
// expect: stone
int loop_scalar() {
  int last;
  for (int i = 0; i < 3; ++i) last = i;
  return last;
}
// Läsningar efter tilldelningen i samma varv är tillåtna.
// rules: STN-17
// expect: stone
int loop_scalar_read_after(int v) {
  int x;
  int s = 0;
  for (int i = 2; i < 5; ++i) {
    const int t = v + i;
    x = t;
    s += x;
  }
  return s + x;
}
// rules: STN-17, STN-75
// expect: stone
int out_array(int v) {
  int a[3];
  fill3(a, v);
  return a[2];
}
// En array i en loop börjar om varje varv.
// rules: STN-17, STN-75
// expect: stone
int loop_in_loop() {
  int s = 0;
  for (int k = 0; k < 2; ++k) {
    int a[3];
    for (int i = 0; i < 3; ++i) a[i] = k;
    s += a[2];
  }
  return s;
}

// --- underkänns

// rules: STN-17, STN-75
// expect: not-stone: local variable 'a' is not initialized: the function writes single elements of 'a' (only a loop that fills it counts)
int loop_partial(int v) {
  int a[4];
  for (int i = 0; i < 3; ++i) a[i] = v;
  return a[3];
}
// rules: STN-17, STN-75
// expect: not-stone: local variable 'a' is not initialized: the function writes single elements of 'a' (only a loop that fills it counts)
int loop_from_one(int v) {
  int a[4];
  for (int i = 1; i < 4; ++i) a[i] = v;
  return a[0];
}
// rules: STN-17
// expect: not-stone: local variable 'last' may be read before it is assigned
int loop_maybe_zero(int n) {
  int last;
  for (int i = 0; i < n; ++i) last = i;
  return last;
}
// rules: STN-17
// expect: not-stone: local variable 'x' may be read before it is assigned
int loop_empty() {
  int x;
  for (int i = 3; i < 3; ++i) x = i;
  return x;
}
// Ett break efter tilldelningen lämnar resten av arrayen.
// rules: STN-17, STN-75
// expect: not-stone: local variable 'a' is not initialized: the function writes single elements of 'a' (only a loop that fills it counts)
int break_after_write(int v) {
  int a[4];
  for (int i = 0; i < 4; ++i) {
    a[i] = i;
    if (v == i) break;
  }
  return a[3];
}
// rules: STN-17
// expect: not-stone: local variable 'x' may be read before it is assigned
int break_before_scalar(int v) {
  int x;
  for (int i = 0; i < 3; ++i) {
    if (v > 0) break;
    x = i;
  }
  return x;
}
// rules: STN-17
// expect: not-stone: local variable 'x' may be read before it is assigned
int conditional_scalar(int v) {
  int x;
  for (int i = 0; i < 3; ++i) {
    if (v > 0) x = i;
  }
  return x;
}
// rules: STN-17
// expect: not-stone: local variable 'x' may be read before it is assigned
int read_in_rhs() {
  int x;
  for (int i = 0; i < 3; ++i) x = x + i;
  return x;
}
// i ändras i kroppen: index hoppar över element.
// rules: STN-17, STN-75
// expect: not-stone: local variable 'a' is not initialized
int index_changed() {
  int a[4];
  for (int i = 0; i < 4; ++i) {
    a[i] = i;
    i += 1;
  }
  return a[3];
}
// rules: STN-17, STN-75
// expect: not-stone: local variable 'a' is not initialized
int reads_other_element() {
  int a[4];
  int s = 0;
  for (int i = 0; i < 4; ++i) {
    a[i] = i;
    s += a[3];
  }
  return s;
}
// rules: STN-17, STN-75
// expect: not-stone: local variable 'a' without initializer is passed to 'fill_then_return', which may return without writing all of 'a'
int out_maybe(int v) {
  int a[3];
  fill_then_return(a, v);
  return a[2];
}
// rules: STN-17, STN-75
// expect: not-stone: local variable 'a' without initializer is passed to 'fill_two', which writes single elements of 'a' (only a loop that fills it counts)
int out_partial(int v) {
  int a[3];
  fill_two(a);
  return a[2] + v;
}

#ifdef PORK_CONSTEXPR
#include <pork/constexpr.hpp>
PORK_CONSTEXPR_CASE("loop_fill", return loop_fill(2) == 5;)
PORK_CONSTEXPR_CASE("loop_fill_le", return loop_fill_le(2) == 6;)
PORK_CONSTEXPR_CASE("loop_scalar", return loop_scalar() == 2;)
PORK_CONSTEXPR_CASE("loop_scalar_read_after", return loop_scalar_read_after(0) == 13;)
PORK_CONSTEXPR_CASE("out_array", return out_array(1) == 3;)
PORK_CONSTEXPR_CASE("loop_in_loop", return loop_in_loop() == 1;)
PORK_CONSTEXPR_CASE("loop_partial", return loop_partial(1) == 1;)
PORK_CONSTEXPR_CASE("loop_from_one", return loop_from_one(1) == 1;)
PORK_CONSTEXPR_CASE("break_after_write", return break_after_write(0) == 3;)
PORK_CONSTEXPR_CASE("out_partial", return out_partial(1) == 1;)
#endif

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"loop_fill", [] { return loop_fill(2) == 5 ? 0 : 1; }},
    {"loop_fill_le", [] { return loop_fill_le(2) == 6 ? 0 : 1; }},
    {"loop_scalar", [] { return loop_scalar() == 2 ? 0 : 1; }},
    {"loop_scalar_read_after", [] { return loop_scalar_read_after(0) == 13 ? 0 : 1; }},
    {"out_array", [] { return out_array(1) == 3 ? 0 : 1; }},
    {"loop_in_loop", [] { return loop_in_loop() == 1 ? 0 : 1; }})
#endif
