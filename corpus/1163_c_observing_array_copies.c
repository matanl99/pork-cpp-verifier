// STN-260: a local initialised from a struct with `const T *p[N]` gives
// p[*] the source's states, as an assignment does.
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
// expect: stone
int copied(int a) {
  struct Item i = {a};
  struct Pair r = {{&i, &i}, 1};
  struct Pair q = r;
  return q.p[1]->n + first(q);
}

// rules: STN-260
// expect: stone: requires non-null 'r', non-empty 'r[*].p[*]'
int copied_pointee(const struct Pair *r) {
  struct Pair q = *r;
  return q.p[1]->n;
}

// rules: STN-260
// expect: not-stone: passes 'a temporary.p[*]', which may be empty, to 'first', which assumes it is not
int copied_null(int a) {
  struct Item i = {a};
  struct Pair r = {{&i, NULL}, 1};
  struct Pair q = r;
  return first(q);
}
