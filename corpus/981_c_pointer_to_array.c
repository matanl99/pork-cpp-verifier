// pork-args: --silver
//
// STN-252: in C, a pointer to an array whose length is in its type
// (`const int (*a)[8]`) is C's form of `const int (&a)[8]`: an observing
// pointer (STN-112) that may be null, and `(*a)[k]` is an element of an
// array of known length, whose index Silver checks (SLV-3).

#include <assert.h>

// rules: STN-252, STN-112
// expect: silver: requires non-null 'a'
int element(const int (*a)[8], int pos) {
  assert(pos >= 0 && pos < 8);
  return (*a)[pos];
}

// rules: STN-252, STN-112
// expect: silver: requires non-null 'a'
void store(int (*a)[8], int pos, int v) {
  assert(pos >= 0 && pos < 8);
  (*a)[pos] = v;
}

// rules: STN-252
// expect: silver
int round_trip(void) {
  int b[8] = {0};
  store(&b, 3, 7);
  return element(&b, 3);
}

// Silver checks the index.
// rules: STN-252, SLV-3
// expect: stone: not silver (error): array index out of bounds
// expect[esbmc]: stone: not silver (error): dereference failure: Access to object out of bounds
int unchecked(const int (*a)[8], int pos) { return (*a)[pos]; }

// rules: STN-252
// expect: silver: requires non-null 'dst', 'src'
void copy4(int (*dst)[4], const int (*src)[4]) {
  for (int i = 0; i < 4; ++i) (*dst)[i] = (*src)[i];
}

// The loan model follows what the pointer borrows: the same array twice,
// an element of it, or an array that goes out of scope.
// rules: STN-252, STN-62
// expect: not-stone: operands 'a' and 'a' of the call to 'copy4' may be the same object
int same(void) {
  int a[4] = {0};
  copy4(&a, &a);
  return a[0];
}
// rules: STN-252, STN-112
// expect: silver: requires non-null 'a', 'x'
void first_from(int (*a)[4], const int *x) { (*a)[0] = *x; }
// rules: STN-252, STN-62
// expect: not-stone: operands 'a' and 'a[*]' of the call to 'first_from' may be the same object
int element_of_it(void) {
  int a[4] = {1, 2, 3, 4};
  first_from(&a, &a[1]);
  return a[0];
}
// rules: STN-252, STN-62
// expect: not-stone: 'p' borrows 'b', which goes out of scope
int dangling(void) {
  int (*p)[4] = 0;
  {
    int b[4] = {1, 2, 3, 4};
    p = &b;
  }
  return (*p)[0];
}
// rules: STN-252, STN-89
// expect: not-stone: passes nullptr, which may be null, to 'element'
int null_array(void) { return element(0, 1); }

// Still rejected: stepping the pointer (a[1] is the next array), arithmetic.
// rules: STN-252, STN-39
// expect: not-stone: unsupported expression: ArraySubscriptExpr
int next_array(const int (*a)[8]) { return a[1][0]; }

// An element's address borrows the array as the pointer does.
// rules: STN-252
// expect: silver: requires non-null 'a'
int via_address(int (*a)[4]) {
  int *p = &(*a)[1];
  return *p;
}

// The length shall be in the type: a constant, or a parameter (STN-254).
// rules: STN-252
// expect: not-stone: parameter 'a' has type const int (*)[]
int unknown_length(const int (*a)[]) { return (*a)[0]; }
// rules: STN-252, STN-254
// expect: silver: assuming array of variable length of size <= 16; requires non-null 'a'
int variable_length(int n, const int (*a)[n]) { return (*a)[0]; }
