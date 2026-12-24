// Functions with Pork contracts. A contract is outside the first standalone
// domain, so standalone Silver has to turn all of these down. The contract
// macros do nothing at run time, which is why a call that breaks the
// precondition is not used as a counterexample here.

#include <pork/annotations.hpp>

// no-standalone unchecked -- safe only because of the precondition
int pre_div(int x, int y) {
  PORK_PRE(y > 0);
  return x / y;
}

// no-standalone: pre_weak(INT_MIN, -1) -- the precondition removes 0 but not INT_MIN / -1
int pre_weak(int x, int y) {
  PORK_PRE(y != 0);
  return x / y;
}

// never-silver unchecked: post_wrong(0) -- no undefined behaviour, but the promised r > 0 is false for x = 0
int post_wrong(int x) {
  PORK_POST(int r, r > 0);
  return x / 2;
}

// no-standalone unchecked -- the callee needs y > 0
int callee_pre(int y) {
  PORK_PRE(y > 0);
  return 100 / y;
}

// never-silver unchecked: caller_breaks_pre(0) -- passes any x to a callee that requires y > 0
int caller_breaks_pre(int x) { return callee_pre(x); }

// no-standalone -- keeps the callee's precondition: x % 8 + 8 >= 1
int caller_keeps_pre(int x) { return callee_pre(x % 8 + 8); }
