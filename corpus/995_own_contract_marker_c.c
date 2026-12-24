// In C as in C++: a project function with the annotation of pork's
// precondition is an ordinary function (STN-256).

#include <pork/annotations.h>

int counter = 0;

// rules: STN-22
// expect: not-stone
__attribute__((annotate("pork::pre"))) static void my_pre(_Bool c) {
  if (c) counter++;
}

// rules: STN-256, STN-23
// expect: not-stone
int twice(int x) {
  my_pre(x > 0);
  return 2 * x;
}

// rules: STN-42
// expect: stone
int quarter(int x) {
  PORK_PRE(x >= 0);
  return x / 4;
}
