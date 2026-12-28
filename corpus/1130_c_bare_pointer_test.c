/* STN-260: in C a condition is a scalar compared with 0 (C17 6.8.4.1;
   the operand of !, 6.5.3.3; of && and ||, 6.5.13, 6.5.14; the first
   operand of ?:, 6.5.15). A pointer standing bare as the condition is a
   null test as `p != NULL` is, for a field and for a parameter; on the
   branch where it says null, a dereference is refused. */

#include <stddef.h>

struct E {
  int n;
};

struct R {
  const struct E *p;
  int k;
};

// rules: STN-260
// expect: stone
int field_not(struct R r) {
  if (!r.p) return 0;
  return r.p->n;
}

// rules: STN-260
// expect: stone
int field_if(struct R r) {
  if (r.p) return r.p->n;
  return 0;
}

// rules: STN-260
// expect: stone
int param_ternary(const struct E *p) { return p ? p->n : 0; }

// rules: STN-260
// expect: stone
int param_and(const struct E *p) { return p && p->n > 0; }

// rules: STN-260
// expect: stone
int param_or(const struct E *p) { return !p || p->n > 0; }

// rules: STN-260
// expect: not-stone: loans: dereferences a pointer, which may be null
int field_untested(struct R r) { return r.p->n; }

// rules: STN-260
// expect: not-stone: loans: dereferences 'p', which may be null
int param_wrong_branch(const struct E *p) {
  if (p) return 0;
  return p->n;
}

// rules: STN-260
// expect: not-stone: loans: dereferences 'p', which may be null
int param_or_wrong(const struct E *p) { return p || p->n > 0; }
