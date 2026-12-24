// pork-args: --extra-arg=-std=gnu11
//
// STN-20: in GNU C glibc writes assert as a statement expression, which
// Stone does not follow. The reason says so and names the help entry that
// points to -std=c11 or -std=c23, where 35_assert_c.c holds.

#include <assert.h>

// rules: STN-20
// help: HLP-GNU-ASSERT-1
// expect: not-stone: loans: cannot follow the loans of StmtExpr, the GNU form of assert
int checked(int a) {
  assert(a >= 0);
  return a;
}

// A statement expression of one's own is rejected for what it is.
// rules: STN-20
// expect: not-stone: unsupported expression: StmtExpr
int own(int a) {
  int b = ({ int t = a; t + 1; });
  return b;
}
