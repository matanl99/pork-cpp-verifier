// STN-260, STN-172: a field `const T *` of a struct of C, T a value type,
// is an observing pointer field. The struct is a value type that bears
// loans: what the pointer borrows goes with every copy, and the struct may
// not outlive it. The field may be null wherever it is read: a read
// through it needs a test on that path. A field `const struct E *` to a
// struct the unit only declares is a handle (STN-181): copied, compared
// and passed on, never read through.

#include <stddef.h>

struct V { int n; };
struct Ref { const struct V *p; int k; };
struct Text { const char *s; size_t len; };
struct E;
struct H { const struct E *h; };

// rules: STN-260, STN-172
// expect: stone
int get(struct Ref r) { return r.p != NULL ? r.p->n : 0; }

// rules: STN-260, STN-172
// expect: stone
int make(int a) {
  struct V v = {a};
  struct Ref r = {&v, 2};
  return get(r);
}

// A compound literal holds what its list holds.
// rules: STN-260, STN-172
// expect: stone
int literal(int a) {
  struct V v = {a};
  return get((struct Ref){&v, 1});
}

// rules: STN-260, STN-172
// expect: stone
struct Ref pass_through(const struct V *v) {
  struct Ref r = {v, 1};
  return r;
}

// rules: STN-260, STN-172
// expect: stone
int pass_use(int a) {
  struct V v = {a};
  struct Ref r = pass_through(&v);
  return r.p != NULL ? r.p->n : 0;
}

// rules: STN-260, STN-172, STN-17
// expect: stone: requires non-null 'out'
void set(struct Ref *out, const struct V *v) {
  out->p = v;
  out->k = 1;
}

// rules: STN-260, STN-172, STN-17
// expect: stone
int use_set(int a) {
  struct V v = {a};
  struct Ref r;
  set(&r, &v);
  return r.p != NULL ? r.p->n : 0;
}

// rules: STN-260, STN-172
// expect: stone
size_t text_len(struct Text t) { return t.len; }

// rules: STN-260, STN-181
// expect: stone
int same_handle(struct H a, const struct E *e) { return a.h == e; }

// --- rejected --------------------------------------------------------------

// rules: STN-260, STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int untested(struct Ref r) { return r.p->n; }

// rules: STN-260, STN-172, STN-92
// expect: not-stone: loans: returns a loan of 'v', which does not outlive the function
struct Ref escape(int a) {
  struct V v = {a};
  struct Ref r = {&v, 2};
  return r;
}

// rules: STN-260, STN-172, STN-92
// expect: not-stone: loans: returns a loan of 'v', which does not outlive the function
struct Ref escape_literal(int a) {
  struct V v = {a};
  return (struct Ref){&v, 1};
}

// rules: STN-260, STN-172, STN-93
// expect: not-stone: loans: returns a loan of 'v', which does not outlive the function
struct Ref escape_copy(int a) {
  struct V v = {a};
  struct Ref r = {&v, 2};
  struct Ref q;
  q = r;
  return q;
}

// rules: STN-260, STN-172, STN-92
// expect: not-stone: loans: returns a loan of 'v', which does not outlive the function
struct Ref escape_call(int a) {
  struct V v = {a};
  return pass_through(&v);
}

// rules: STN-260, STN-172, STN-92
// expect: not-stone: loans: stores a loan of 'v', which does not outlive the function
void store_local(struct Ref *out, int a) {
  struct V v = {a};
  out->p = &v;
  out->k = 0;
}

// rules: STN-260, STN-172
// expect: not-stone: loans: 'r' borrows 'v', which goes out of scope
int out_of_scope(void) {
  struct Ref r = {NULL, 0};
  {
    struct V v = {1};
    r.p = &v;
  }
  return r.p != NULL ? r.p->n : 0;
}

// No indexing and no arithmetic, as for any pointer.
// rules: STN-260, STN-172
// expect: not-stone: unsupported expression: ArraySubscriptExpr on a pointer
int text_first(struct Text t) { return t.s != NULL ? t.s[0] : 0; }
