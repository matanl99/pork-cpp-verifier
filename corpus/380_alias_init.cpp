// P-30 del 2 (STN-17): en lokal skalär utan initierare får sitt värde genom en
// lokal pekare (`int* p = &x; *p = 1;`) eller genom en const lokal lambda som
// fångar den med `&` och skriver den på varje väg (`init();`). Bara de två
// formerna: pekaren används bara som `*p = e` och `*p`, lambdan bara som
// `f()`. Allt annat underkänns som förut. Ingen std-header: körningarna går
// också under MSan.

int fill(int* q);

// --- godtas

// rules: STN-17
// expect: stone
int vp_ok() {
  int x;
  int* p = &x;
  *p = 1;
  return x;
}
// rules: STN-17
// expect: stone
int vp_read_through(int v) {
  int x;
  int* p = &x;
  *p = v;
  return *p + x;
}
// rules: STN-17
// expect: stone
int vp_both_branches(bool c) {
  int x;
  int* p = &x;
  if (c) *p = 1;
  else x = 2;
  return x;
}
// rules: STN-17
// expect: stone
int vl_ok() {
  int x;
  const auto init = [&x] { x = 1; };
  init();
  return x;
}
// rules: STN-17
// expect: stone
int vl_two(int v) {
  int x;
  int y;
  const auto init = [&x, &y, v] {
    x = v;
    y = v + 1;
  };
  init();
  return x + y;
}
// rules: STN-17
// expect: stone
int vl_steps(bool c) {
  int x;
  const auto init = [&x, c] {
    if (c) x = 1;
    else x = 2;
    x = x + 1;
  };
  init();
  return x;
}

// --- underkänns

// rules: STN-17
// expect: not-stone: takes the address of local variable 'x' without initializer before it is assigned
int vp_bad() {
  int x;
  int* p = &x;
  int r = x;
  *p = 1;
  return r;
}
// rules: STN-17
// expect: not-stone: takes the address of local variable 'x' without initializer before it is assigned
int vp_cond(bool c) {
  int x;
  int* p = &x;
  if (c) *p = 1;
  return x;
}
// rules: STN-17
// expect: not-stone: takes the address of local variable 'x' without initializer before it is assigned
int vp_read_first() {
  int x;
  int* p = &x;
  int r = *p;
  *p = 1;
  return r + x;
}
// rules: STN-17
// expect: not-stone: takes the address of local variable 'x' without initializer before it is assigned
int vp_repoint() {
  int x;
  int y = 0;
  int* p = &x;
  p = &y;
  *p = 1;
  return x;
}
// rules: STN-17
// expect: not-stone: takes the address of local variable 'x' without initializer before it is assigned
int vp_copy() {
  int x;
  int* p = &x;
  int* q = p;
  *q = 1;
  return x;
}
// rules: STN-17
// expect: not-stone: takes the address of local variable 'x' without initializer before it is assigned
int vp_compound() {
  int x;
  int* p = &x;
  *p += 1;
  return x;
}
// rules: STN-17
// expect: not-stone: takes the address of local variable 'x' without initializer before it is assigned
int vp_pass() {
  int x;
  int* p = &x;
  fill(p);
  return x;
}
// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is captured by a lambda
int vl_bad() {
  int x;
  const auto init = [&x] { x = 1; };
  int r = x;
  init();
  return r;
}
// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is captured by a lambda
int vl_cond(bool c) {
  int x;
  const auto init = [&x, c] {
    if (c) x = 1;
  };
  init();
  return x;
}
// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is captured by a lambda
int vl_never() {
  int x;
  const auto init = [&x] { x = 1; };
  return x;
}
// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is captured by a lambda
int vl_branch(bool c) {
  int x;
  const auto init = [&x] { x = 1; };
  if (c) init();
  return x;
}
// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is captured by a lambda
int vl_not_const() {
  int x;
  auto init = [&x] { x = 1; };
  init();
  return x;
}
// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is captured by a lambda
int vl_reads_first() {
  int x;
  const auto init = [&x] {
    int t = x;
    x = t + 1;
  };
  init();
  return x;
}
// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is captured by a lambda
int vl_by_copy() {
  int x;
  const auto init = [&x] { x = 1; };
  const auto other = init;
  other();
  return x;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
int fill(int* q) { return q != nullptr ? 0 : 1; }
PORK_RUN_CASES(
    {"vp_ok", [] { return vp_ok() == 1 ? 0 : 1; }},
    {"vp_read_through", [] { return vp_read_through(2) == 4 ? 0 : 1; }},
    {"vp_both_branches", [] { return vp_both_branches(false) + vp_both_branches(true) == 3 ? 0 : 1; }},
    {"vl_ok", [] { return vl_ok() == 1 ? 0 : 1; }},
    {"vl_two", [] { return vl_two(2) == 5 ? 0 : 1; }},
    {"vl_steps", [] { return vl_steps(true) + vl_steps(false) == 5 ? 0 : 1; }},
    {"vp_bad", [] { return vp_bad() == 7 ? 1 : 0; }},
    {"vp_cond", [] { return vp_cond(false) == 7 ? 1 : 0; }},
    {"vp_read_first", [] { return vp_read_first() == 7 ? 1 : 0; }},
    {"vp_repoint", [] { return vp_repoint() == 7 ? 1 : 0; }},
    {"vp_compound", [] { return vp_compound() == 7 ? 1 : 0; }},
    {"vp_pass", [] { return vp_pass() == 7 ? 1 : 0; }},
    {"vl_bad", [] { return vl_bad() == 7 ? 1 : 0; }},
    {"vl_cond", [] { return vl_cond(false) == 7 ? 1 : 0; }},
    {"vl_never", [] { return vl_never() == 7 ? 1 : 0; }},
    {"vl_branch", [] { return vl_branch(false) == 7 ? 1 : 0; }},
    {"vl_reads_first", [] { return vl_reads_first() == 7 ? 1 : 0; }})
#endif
