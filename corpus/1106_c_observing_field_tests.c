// STN-172, STN-260: in C, the field of a struct reached through a pointer
// parameter that the function never changes is non-null after a test,
// and a braced, designated or compound-literal initializer that gives the
// field `&x` makes it non-null. A whole struct assigned (`r = z`,
// `*r = z`, `o.r = z`) forgets what was known of its fields.

#include <stddef.h>

struct V { int n; };
struct Ref { const struct V *p; int k; };
struct Two { struct Ref in; const struct V *q; };

// rules: STN-172, STN-260
// expect: stone: requires non-null 'r'
int through_pointer(const struct Ref *r) { return r->p != NULL ? r->p->n : 0; }

// rules: STN-172, STN-260
// expect: stone
int braced(int a) {
  struct V v = {a};
  struct Ref r = {&v, 1};
  return r.p->n;
}

// rules: STN-172, STN-260
// expect: stone
int designated(int a) {
  struct V v = {a};
  struct Ref r = {.k = 1, .p = &v};
  return r.p->n;
}

// rules: STN-172, STN-260
// expect: stone
int nested(int a) {
  struct V v = {a};
  struct Two t = {{&v, 1}, &v};
  return t.in.p->n + t.q->n;
}

// rules: STN-172, STN-260
// expect: stone
int literal(int a) {
  struct V v = {a};
  struct Ref r = (struct Ref){&v, 1};
  return r.p->n;
}

// rules: STN-172, STN-260
// expect: not-stone: loans: dereferences a pointer, which may be null
int zero(void) {
  struct Ref r = {0};
  return r.p->n;
}

// rules: STN-172, STN-260
// expect: not-stone: loans: dereferences a pointer, which may be null
int reassigned(const struct Ref *r, const struct Ref *q) {
  if (r->p == NULL) return 0;
  r = q;
  return r->p->n;
}

// --- a whole struct assigned: what was known of its fields is gone -----------

struct Outer { struct Ref r; int m; };

// rules: STN-172, STN-260
// expect: not-stone: loans: dereferences a pointer, which may be null
int assigned_from_pointer(int a, const struct Ref *z) {
  struct V v = {a};
  struct Ref r;
  r.p = &v;
  r.k = 1;
  r = *z;
  return r.p->n;
}

// rules: STN-172, STN-260
// expect: not-stone: loans: dereferences a pointer, which may be null
int assigned_null_literal(int a) {
  struct V v = {a};
  struct Ref r;
  r.p = &v;
  r.k = 1;
  r = (struct Ref){NULL, 2};
  return r.p->n;
}

// rules: STN-172, STN-260
// expect: not-stone: loans: dereferences a pointer, which may be null
int braced_then_null_literal(int a) {
  struct V v = {a};
  struct Ref r = {&v, 1};
  r = (struct Ref){NULL, 2};
  return r.p->n;
}

// rules: STN-172, STN-260
// expect: not-stone: loans: dereferences a pointer, which may be null
int braced_then_null_local(int a) {
  struct V v = {a};
  struct Ref r = {&v, 1};
  struct Ref z = {NULL, 2};
  r = z;
  return r.p->n;
}

// rules: STN-172, STN-260
// expect: not-stone: loans: dereferences a pointer, which may be null
int braced_then_zero_local(int a) {
  struct V v = {a};
  struct Ref r = {&v, 1};
  struct Ref z = {0};
  r = z;
  return r.p->n;
}

// rules: STN-172, STN-260
// expect: not-stone: loans: dereferences a pointer, which may be null
int assigned_through_pointer(struct Ref *r) {
  if (r->p == NULL) return 0;
  *r = (struct Ref){NULL, 2};
  return r->p->n;
}

// rules: STN-172, STN-260
// expect: not-stone: loans: dereferences a pointer, which may be null
int assigned_field(int a) {
  struct V v = {a};
  struct Outer o = {{&v, 1}, 2};
  struct Ref t = {NULL, 1};
  o.r = t;
  return o.r.p->n;
}

// rules: STN-172, STN-260
// expect: stone
int assigned_address_literal(int a) {
  struct V v = {a};
  struct Ref r = {NULL, 1};
  r = (struct Ref){&v, 2};
  return r.p->n;
}
