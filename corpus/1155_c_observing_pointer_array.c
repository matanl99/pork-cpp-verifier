// STN-260: a field `const T *p[N]` of a struct of C is a fixed array of
// observing pointers. All its elements are one place p[*]: non-null after
// an initializer that gives each element something not null, maybe null
// after a write of one that may be null; a test of one element says
// nothing of the others. A read through an element of a parameter's struct
// is a requirement on the caller. The struct holds the loans of all its
// elements.

#include <stddef.h>

struct Item { int n; };
struct Pair { const struct Item *p[2]; int k; };

// rules: STN-260
// expect: stone: requires non-empty 'r.p[*]'
int first(struct Pair r) { return r.p[0]->n; }

// rules: STN-260
// expect: stone: requires non-null 'x', non-empty 'x[*].p[*]'
int second(const struct Pair *x) { return x->p[1]->n; }

// rules: STN-260
// expect: stone: requires non-null 'x'
int count(const struct Pair *x) { return x->k; }

// rules: STN-260
// expect: stone
int both_given(int a) {
  struct Item i = {a};
  struct Item j = {a + 1};
  struct Pair r = {{&i, &j}, 2};
  return r.p[0]->n + r.p[1]->n + first(r);
}

// rules: STN-260
// expect: stone
int from_literal(int a) {
  struct Item i = {a};
  return first((struct Pair){{&i, &i}, 1});
}

// rules: STN-260
// expect: not-stone: dereferences a pointer, which may be null
int one_null(int a) {
  struct Item i = {a};
  struct Pair r = {{&i, NULL}, 2};
  return r.p[1]->n;
}

// A missing element is null.
// rules: STN-260
// expect: not-stone: dereferences a pointer, which may be null
int one_missing(int a) {
  struct Item i = {a};
  struct Pair r = {{&i}, 1};
  return r.p[0]->n;
}

// rules: STN-260
// expect: not-stone: passes 'a temporary.p[*]', which may be empty, to 'first'
int null_to_caller(int a) {
  struct Item i = {a};
  struct Pair r = {{&i, NULL}, 1};
  return first(r);
}

// rules: STN-260
// expect: not-stone: passes 'a temporary.p[*]', which may be empty, to 'first'
int null_literal_to_caller(int a) {
  struct Item i = {a};
  return first((struct Pair){{&i, NULL}, 1});
}

// rules: STN-260
// expect: not-stone: dereferences a pointer, which may be null
int written_null(int a) {
  struct Item i = {a};
  struct Pair r = {{&i, &i}, 2};
  const struct Item *none = NULL;
  r.p[0] = none;
  return r.p[0]->n;
}

// rules: STN-260
// expect: stone: requires non-null 'x'
void clear_first(struct Pair *x) { x->p[0] = NULL; }

// rules: STN-260
// expect: not-stone: dereferences a pointer, which may be null
int cleared_by_call(int a) {
  struct Item i = {a};
  struct Pair r = {{&i, &i}, 2};
  clear_first(&r);
  return r.p[0]->n;
}

// rules: STN-260
// expect: not-stone: returns a loan of 'i', which does not outlive the function
const struct Item *escapes(void) {
  struct Item i = {1};
  struct Pair r = {{&i, &i}, 1};
  return r.p[1];
}
