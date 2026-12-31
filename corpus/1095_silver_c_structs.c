// pork-args: --silver
//
// SLV-200: a struct of C (STN-260) is translated as itself. A braced list
// and a compound literal are its compound literal, a local without an
// initializer starts arbitrary (Stone has shown each field is written
// first), and copies, memcpy and memset are as in C. Errors in the fields
// are found; a pointer to a struct the unit does not define is not
// translated, as in C++.

#include <limits.h>
#include <string.h>

struct P { int x; int y; };
struct In { int a; int b; };
struct Out { struct In in; int k; };
struct Name { char s[8]; int n; };
struct E;

// rules: SLV-200
// expect: silver
struct P make(int x, int y) {
  struct P p = {x, y};
  return p;
}

// rules: SLV-200
// expect: silver
struct P make_literal(int x) { return (struct P){.y = x}; }

// rules: SLV-200
// expect: stone: not silver (error): division by zero in 10 / p.y at
// expect[esbmc]: stone: not silver (error): division by zero at
int divide(struct P p) { return 10 / p.y; }

// rules: SLV-200
// expect: silver
int divide_checked(struct P p) {
  if (p.y == 0) return 0;
  return 10 / p.y;
}

// rules: SLV-200
// expect: stone: not silver (error): arithmetic overflow on signed + in p->x + 1 at
// expect[esbmc]: stone: not silver (error): arithmetic overflow on signed + at
void bump(struct P *p) { p->x = p->x + 1; }

// rules: SLV-200
// expect: silver
int fields_then_read(int a) {
  struct P p;
  p.x = a;
  p.y = 2;
  return p.x == p.y;
}

// rules: SLV-200
// expect: silver
int nested_whole(int a) {
  struct Out o;
  o.in = (struct In){a, 2};
  o.k = 3;
  return o.in.a == o.k;
}

// rules: SLV-200
// expect: silver
int copy_field(struct P p) {
  struct P q;
  q = p;
  return q.y;
}

// rules: SLV-200
// expect: silver: assuming memset
int zeroed(void) {
  struct P p;
  memset(&p, 0, sizeof p);
  return 10 / (p.x + 1);
}

// rules: SLV-200
// expect: stone: not silver (error): array index out of bounds at
// expect[esbmc]: stone: not silver (error): array bounds violated
int name_at(struct Name n, int i) { return n.s[i]; }

// rules: SLV-200
// expect: silver
int name_first(struct Name n) { return n.s[0]; }

// rules: SLV-200, STN-181
// expect: stone: not silver (not supported yet): Silver does not handle incomplete type struct E
int opaque(const struct E *e) { return e != 0; }
