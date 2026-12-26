// Calls of functions in defs.c with `&x` of a local without initializer
// (STN-17, the out-pointer form): the fact about the parameter decides.
#include "lib.h"

// rules: STN-17
// expect: stone
int scalar_other_unit(void) {
  int x;
  set_one(&x);
  return x;
}

// rules: STN-17, STN-260
// expect: stone
int struct_other_unit(int v) {
  struct P p;
  fill(&p, v);
  return p.y;
}

// rules: STN-17, STN-260
// expect: not-stone: local variable 'p' without initializer is passed to 'fill_half', which may return without writing all of 'out'
int half_other_unit(int v) {
  struct P p;
  fill_half(&p, v);
  return p.y;
}

// No body anywhere: no fact.
// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is passed to 'declared_only', which is not analysed
int no_body(void) {
  int x;
  declared_only(&x);
  return x;
}
