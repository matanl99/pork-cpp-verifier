// STN-260: a requirement on p[*] (`const T *p[N]` in a struct of C) is met
// at the call only by a place known non-null, or one from the caller's
// own entry, which then requires it in turn. An element of an array of
// structs has no state for p[*], so it may be null.
#include <stddef.h>

struct Item {
  int n;
};

struct Pair {
  const struct Item *p[2];
  int k;
};

// rules: STN-260
// expect: stone: requires non-empty 'r.p[*]'
int first(struct Pair r) { return r.p[0]->n; }

// rules: STN-260
// expect: stone: requires non-null 'r', non-empty 'r[*].p[*]'
int first_through(const struct Pair *r) { return r->p[0]->n; }

// rules: STN-260
// expect: stone: requires non-empty 'r.p[*]'
int passes_copy(struct Pair r) { return first(r); }

// rules: STN-260
// expect: stone: requires non-null 'r', non-empty 'r[*].p[*]'
int passes_pointee(const struct Pair *r) { return first(*r) + first_through(r); }

// rules: STN-260
// expect: stone
int given(int a) {
  struct Item i = {a};
  struct Pair r = {{&i, &i}, 1};
  return passes_copy(r) + passes_pointee(&r);
}

// rules: STN-260
// expect: not-stone: passes 'a temporary.p[*]', which may be empty, to 'passes_copy', which assumes it is not
int null_two_levels(int a) {
  struct Item i = {a};
  struct Pair r = {{NULL, &i}, 1};
  return passes_copy(r);
}

// rules: STN-260
// expect: not-stone: passes 'a temporary.p[*]', which may be empty, to 'first', which assumes it is not
int array_element_copy(int a) {
  struct Item i = {a};
  struct Pair v[1] = {{{NULL, &i}, 1}};
  return first(v[0]);
}

// rules: STN-260
// expect: not-stone: passes 'v[*].p[*]', which may be empty, to 'first_through', which assumes it is not
int array_element_pointer(int a) {
  struct Item i = {a};
  struct Pair v[1] = {{{NULL, &i}, 1}};
  return first_through(&v[0]);
}

// A struct assigned whole gets the states of its source: a parameter's
// is then required of the caller, a call's result may hold anything.
// rules: STN-260
// expect: stone: requires non-empty 'r2.p[*]'
int assigned_from(struct Pair r, struct Pair r2) {
  r = r2;
  return r.p[0]->n;
}

// rules: STN-260
// expect: not-stone: passes 'a temporary.p[*]', which may be empty, to 'assigned_from', which assumes it is not
int assigned_null(int a) {
  struct Item i = {a};
  struct Pair r = {{&i, &i}, 1};
  struct Pair r2 = {{NULL, NULL}, 0};
  return assigned_from(r, r2);
}

// rules: STN-260
// expect: stone
int assigned_local(int a, struct Pair r) {
  struct Item i = {a};
  struct Pair q = {{&i, &i}, 1};
  r = q;
  return r.p[1]->n;
}

struct Pair made(void);

// rules: STN-260
// expect: not-stone: dereferences a pointer, which may be null
int assigned_call(struct Pair r) {
  r = made();
  return r.p[1]->n;
}
