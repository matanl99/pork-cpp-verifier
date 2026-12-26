// STN-260: structs of C. A complete struct whose fields are value types or
// owned arrays of them is a value type; the forms not decided yet are
// rejected, each named. A local without an initializer is written field by
// field before it is read, as an int is (STN-17); a nested struct field is
// written whole. memcmp over a struct is rejected.

#include <string.h>

struct P { int x; int y; };
struct In { int a; int b; };
struct Out { struct In in; int k; };
struct Arr { int v[4]; struct P ps[2]; };
typedef struct { int u; } T;
struct E;

// rules: STN-260
// expect: stone
struct P make(int x, int y) {
  struct P p = {x, y};
  return p;
}

// rules: STN-260
// expect: stone
struct P make_designated(int x) {
  struct P p = {.y = x};
  return p;
}

// rules: STN-260
// expect: stone
struct P make_literal(int x) { return (struct P){x, 1}; }

// rules: STN-260
// expect: stone
int first_of(struct P p) { return p.x; }

// rules: STN-260
// expect: stone
int both(struct P p) { return p.x == p.y; }

// rules: STN-260
// expect: stone
int literal_argument(int a) { return first_of((struct P){a, a}); }

// rules: STN-260
// expect: not-stone: takes the address of a compound literal (STN-260: a compound literal is a value)
int literal_address(int a) { const struct P *p = &(struct P){a, a}; return p->x; }

// rules: STN-260, STN-12
// expect: stone: requires non-null 'p'
void move_by(struct P *p, int d) { p->x = d; }

// rules: STN-260, STN-17
// expect: stone
struct P copy(struct P p) {
  struct P q;
  q = p;
  return q;
}

// rules: STN-260, STN-17
// expect: stone
int fields_then_read(int a) {
  struct P p;
  p.x = a;
  p.y = 2;
  return both(p);
}

// rules: STN-260, STN-17
// expect: not-stone: local variable 'p' is not initialized: the function reads 'p.y' before writing it
int read_before_write(void) {
  struct P p;
  p.x = 1;
  return p.y;
}

// rules: STN-260, STN-17
// expect: not-stone: local variable 'p' is not initialized: the function reads 'p.x' before writing it
int one_path(int c) {
  struct P p;
  if (c) {
    p.x = 1;
    p.y = 2;
  }
  return p.x;
}

// rules: STN-260, STN-17
// expect: stone
int nested_whole(int a) {
  struct Out o;
  o.in = (struct In){a, 2};
  o.k = 3;
  return o.in.a == o.k;
}

// rules: STN-260, STN-17
// expect: not-stone: local variable 'o' is not initialized: the function writes a field of 'o.in' before 'o.in' is written whole (a struct field is written whole, STN-260)
int nested_field(int a) {
  struct Out o;
  o.in.a = a;
  o.in.b = 1;
  o.k = 3;
  return o.in.b;
}

// rules: STN-260, STN-75
// expect: stone
int array_fields(struct Arr r) { return r.v[1] + r.ps[1].x; }

// rules: STN-260, STN-75
// expect: not-stone: local variable 'ps' is not initialized
int local_array(void) {
  struct P ps[2];
  ps[0].x = 1;
  return ps[0].x;
}

// rules: STN-260
// expect: stone
int untagged(T t) { return t.u; }

// rules: STN-260, STN-17
// expect: stone: assuming memcpy
int memcpy_whole(struct P p) {
  struct P q;
  memcpy(&q, &p, sizeof q);
  return q.x;
}

// rules: STN-260, STN-17
// expect: stone: assuming memset
int memset_whole(void) {
  struct P p;
  memset(&p, 0, sizeof p);
  return p.x;
}

// rules: STN-260
// expect: not-stone: memcmp over a struct of C (struct P): it compares the padding bytes too, whose values are indeterminate; compare the fields instead (STN-260)
int compare_bytes(struct P a, struct P b) { return memcmp(&a, &b, sizeof a) == 0; }

// rules: STN-260, STN-39
// expect: not-stone: memcpy into 'b' reinterprets a value of type struct P, which is or holds a struct of C, whose bytes are not read for now (STN-260)
int to_bytes(struct P p) {
  unsigned char b[sizeof p];
  memcpy(b, &p, sizeof p);
  return b[0];
}

// rules: STN-260, STN-17
// expect: not-stone: local variable 's' is not initialized: the function takes the address of 's' before every field is written (as for an int, STN-17)
int out_parameter(void) {
  struct P s;
  move_by(&s, 1);
  return s.x;
}

// rules: STN-260, STN-181
// expect: stone
int opaque(const struct E *e) { return e != 0; }
