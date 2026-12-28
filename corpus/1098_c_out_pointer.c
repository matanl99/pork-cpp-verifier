// STN-17, the out-pointer form: a local without initializer passed as `&x`
// to a `T *out` parameter of a function whose body is analysed and that
// writes all of `*out` (for a struct of C, every field) on every normal
// return path before reading it, counts as assigned after the call. The
// callee uses the pointer only as `*out` and `out->f`: it does not store,
// pass on, compare or offset it. A caller that then reads only some fields
// needs only those written on every return (per part).

#include <assert.h>

struct P { int x; int y; };
struct Q { struct P in; int z; };

int sink(int *p);

// rules: STN-17
// expect: stone: requires non-null 'out'
void set(int *out) { *out = 5; }

// rules: STN-17
// expect: stone
int use_set(void) {
  int x;
  set(&x);
  return x;
}

// rules: STN-17, STN-260
// expect: stone: requires non-null 'out'
void init(struct P *out, int a) {
  out->x = a;
  out->y = a + 1;
}

// rules: STN-17, STN-260
// expect: stone
int use_init(int a) {
  struct P p;
  init(&p, a);
  return p.y;
}

// A nested struct written whole, and `*out = v`.
// rules: STN-17, STN-260
// expect: stone: requires non-null 'out'
void whole(struct Q *out, struct P p) {
  out->in = p;
  (*out).z = 3;
}

// rules: STN-17, STN-260
// expect: stone
int use_whole(struct P p) {
  struct Q q;
  whole(&q, p);
  return q.in.y;
}

// rules: STN-17, STN-260
// expect: stone: requires non-null 'out'
void copy(struct P *out, struct P v) { *out = v; }

// rules: STN-17, STN-260
// expect: stone
int use_copy(struct P v) {
  struct P p;
  copy(&p, v);
  return p.x;
}

// After it is written, `*out` may be read and changed.
// rules: STN-17
// expect: stone: requires non-null 'out'
void count(int *out) {
  *out = 0;
  ++*out;
  *out += *out;
}

// rules: STN-17
// expect: stone
int use_count(void) {
  int x;
  count(&x);
  return x;
}

// rules: STN-17
// expect: stone
int use_two(void) {
  int x;
  int y;
  set(&x);
  set(&y);
  return x + y;
}

// All or nothing: one field is not the struct.
// rules: STN-17, STN-260
// expect: stone: requires non-null 'out'
void half(struct P *out) { out->x = 1; }

// Per part (STN-17): reads only p.x, which half writes on every return.
// rules: STN-17, STN-260
// expect: stone
int use_half(void) {
  struct P p;
  half(&p);
  return p.x;
}

// rules: STN-17
// expect: stone: requires non-null 'out'
void sometimes(int *out, int c) {
  if (c)
    *out = 1;
}

// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is passed to 'sometimes', which may return without writing all of 'out'
int use_sometimes(int c) {
  int x;
  sometimes(&x, c);
  return x;
}

// rules: STN-17
// expect: stone: requires non-null 'out'
void reads_first(int *out) {
  int t = *out;
  *out = t;
}

// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is passed to 'reads_first', which reads '*out' before writing it
int use_reads_first(void) {
  int x;
  reads_first(&x);
  return x;
}

// rules: STN-17, STN-260
// expect: stone: requires non-null 'out'
void reads_field(struct P *out) {
  out->x = out->y;
  out->y = 1;
}

// rules: STN-17, STN-260
// expect: not-stone: local variable 'p' without initializer is passed to 'reads_field', which reads 'out->y' before writing it
int use_reads_field(void) {
  struct P p;
  reads_field(&p);
  return p.x;
}

// rules: STN-17, STN-260
// expect: stone: requires non-null 'out'
void by_parts(struct Q *out) {
  out->in.x = 1;
  out->in.y = 2;
  out->z = 3;
}

// rules: STN-17, STN-260
// expect: not-stone: local variable 'q' without initializer is passed to 'by_parts', which writes a field of 'out->in' before 'out->in' is written whole
int use_by_parts(void) {
  struct Q q;
  by_parts(&q);
  return q.z;
}

// The pointer passed on, compared or indexed: not an out pointer.
// rules: STN-17
// expect: not-stone: calls 'sink' with no definition in the analysed sources
void passes(int *out) {
  *out = 1;
  sink(out);
}

// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is passed to 'passes', which uses 'out' other than as '*out' or 'out->f' (an out pointer is not stored, passed on, compared or offset)
int use_passes(void) {
  int x;
  passes(&x);
  return x;
}

// rules: STN-17
// expect: stone: requires non-null 'out'
void compares(int *out, int *other) {
  *out = 1;
  if (out == other)
    *out = 2;
}

// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is passed to 'compares', which uses 'out' other than as '*out' or 'out->f'
int use_compares(void) {
  int x;
  int y = 0;
  compares(&x, &y);
  return x;
}

// rules: STN-17
// expect: not-stone: unsupported expression: ArraySubscriptExpr on a pointer
void indexed(int *out) { out[0] = 1; }

// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is passed to 'indexed', which uses 'out' other than as '*out' or 'out->f'
int use_indexed(void) {
  int x;
  indexed(&x);
  return x;
}

void declared(int *out);

// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is passed to 'declared', which is not analysed
int use_declared(void) {
  int x;
  declared(&x);
  return x;
}

// A read of x before the call is still a read of an indeterminate value.
// rules: STN-17
// expect: not-stone: local variable 'x' may be read before it is assigned
int read_before(void) {
  int x;
  int y = x;
  set(&x);
  return x + y;
}

// A failed assert does not return (__assert_fail): the path is no return
// path, and the callee still writes all of *out on every one. A plain
// return before the write still leaves it unwritten.
// rules: STN-17, STN-130
// expect: stone: requires non-null 'out'
void checked(int a, int *out) {
  assert(a >= 0);
  *out = a;
}

// rules: STN-17
// expect: stone
int use_checked(int a) {
  int x;
  checked(a, &x);
  return x;
}

// rules: STN-17, STN-130
// expect: stone: requires non-null 'out'
void checked_early(int a, int *out) {
  assert(a != 3);
  if (a < 0) return;
  *out = a;
}

// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is passed to 'checked_early', which may return without writing all of 'out'
int use_checked_early(int a) {
  int x;
  checked_early(a, &x);
  return x;
}
