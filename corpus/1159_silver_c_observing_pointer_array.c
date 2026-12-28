// pork-args: --silver
//
// SLV-201: a field `const T *p[N]` of a struct of C (STN-260) is an array
// of pointers in C. An input's element is null or the address of an object
// of its own. A read through an element is checked: Stone leaves the
// element's non-null state to the caller ("requires non-empty 'r.p[*]'"),
// which the model does not assume, so a function that reads one without a
// test is Stone but not Silver. A test of the element is enough for Silver.

#include <limits.h>
#include <stddef.h>

struct Item { int n; };
struct Pair { const struct Item *p[2]; int k; };

// rules: SLV-201, STN-260
// expect: stone: not silver (error): observing pointer element is not null
// expect[esbmc]: stone: not silver (error): dereference failure: pointer NULL
int first(struct Pair r) { return r.p[0]->n; }

// rules: SLV-201, STN-260
// expect: silver: requires non-empty 'r.p[*]'
int first_tested(struct Pair r) {
  if (r.p[0] == NULL) return 0;
  return r.p[0]->n == r.k;
}

// rules: SLV-201, STN-260
// expect: silver
int both_given(int a) {
  struct Item i = {a};
  struct Item j = {a / 2};
  struct Pair r = {{&i, &j}, 2};
  return r.p[0]->n == r.p[1]->n;
}

// rules: SLV-201, STN-260
// expect: silver
int from_literal(int a) {
  struct Item i = {a};
  return first_tested((struct Pair){{&i, &i}, a});
}

// An index the caller gives is checked as any array index.
// rules: SLV-201, STN-260
// expect: stone: not silver (error): array index out of bounds
// expect[esbmc]: stone: not silver (error): array bounds violated
int at(struct Pair r, int k) {
  if (r.p[1] == NULL) return 0;
  return r.p[k] != NULL;
}

// The element's object has an arbitrary value: errors in it are found.
// rules: SLV-201, STN-260
// expect: stone: not silver (error): arithmetic overflow on signed +
int sum(int a) {
  struct Item i = {a};
  struct Pair r = {{&i, &i}, 2};
  return r.p[0]->n + r.p[1]->n;
}

// rules: SLV-201, STN-260
// expect: silver
int rewritten(int a) {
  struct Item i = {a};
  struct Item j = {INT_MAX};
  struct Pair r = {{&i, &i}, 2};
  r.p[1] = &j;
  return r.p[1]->n == INT_MAX;
}
