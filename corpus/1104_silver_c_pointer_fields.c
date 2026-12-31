// pork-args: --silver
//
// STN-260, SLV-200, SLV-201: an observing pointer field of a struct of C
// is a pointer in C, as in a C++ class: null, or an object of its own for
// an input. A read through it is checked. A handle to a struct the unit
// only declares is a placeholder (SLV-117), as in C++: the struct's other
// fields are proved, a use of the handle is not translated.

#include <stddef.h>

struct V { int n; };
struct Ref { const struct V *p; int k; };
struct Two { struct Ref in; const struct V *q; };
struct E;
struct H { const struct E *h; int k; };

// rules: STN-260, SLV-200, SLV-201
// expect: stone: not silver (error): division by zero in r.p->n / r.k
// expect[esbmc]: stone: not silver (error): arithmetic overflow on signed /
int get(struct Ref r) { return r.p != NULL ? r.p->n / r.k : 0; }

// rules: STN-260, SLV-200, SLV-201
// expect: silver
int k_only(struct Ref r) { return r.k; }

// rules: STN-260, SLV-200, SLV-201
// expect: silver: requires non-null 'r'
int checked(const struct Ref *r) { return r->p != NULL && r->k > 0 ? r->p->n / r->k : 0; }

// rules: STN-260, SLV-200, SLV-201
// expect: stone: not silver (error): division by zero in 100 / r.p->n
// expect[esbmc]: stone: not silver (error): division by zero
int through(struct Ref r) { return r.p != NULL ? 100 / r.p->n : 0; }

// rules: STN-260, SLV-200, SLV-201
// expect: silver: requires non-null 't'
int nested(const struct Two *t) { return t->in.p != NULL && t->q != NULL ? t->in.p->n % 9 + t->q->n % 9 : 0; }

// rules: STN-260, SLV-200, SLV-201
// expect: silver
int caller(int a) {
  struct V v = {a};
  struct Ref r = {&v, 2};
  return get(r);
}

// rules: STN-260, SLV-200, SLV-201
// expect: silver
int reassigned(int a, int b) {
  struct V v = {a};
  struct V w = {b};
  struct Ref r = {&v, 1};
  r.p = &w;
  return r.p->n;
}

// rules: STN-181, STN-260, SLV-200, SLV-117
// expect: silver
int handle(struct H h) { return h.k; }

// rules: STN-181, STN-260, SLV-200, SLV-117
// expect: silver
int handle_tested(struct H h) {
  if (h.h == NULL) return 0;
  return h.k;
}

// rules: STN-181, STN-260, SLV-200, SLV-117
// expect: stone: not silver (error): division by zero in 10 / h.k
// expect[esbmc]: stone: not silver (error): division by zero
int handle_divides(struct H h) { return 10 / h.k; }

// rules: STN-181, STN-260, SLV-200, SLV-117
// expect: stone: not silver (not supported yet): Silver does not handle incomplete type struct E
const struct E *handle_given(struct H h) { return h.h; }
