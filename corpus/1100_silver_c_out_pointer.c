// pork-args: --silver
//
// STN-17, the out-pointer form, in Silver: the callee's writes through
// `*out` and `out->f` are the caller's values after the call.

struct P { int x; int y; };

// rules: STN-17, STN-260
// expect: silver: requires non-null 'out'
void init(struct P *out, int a) {
  out->x = a;
  out->y = a / 2;
}

// rules: STN-17, STN-260
// expect: silver
int use_init(int a) {
  struct P p;
  init(&p, a);
  return p.x - p.y;
}

// rules: STN-17
// expect: silver: requires non-null 'out'
void set(int *out, int v) { *out = v; }

// rules: STN-17
// expect: silver
int use_set(void) {
  int x;
  set(&x, 5);
  return 10 / x;
}

// The value written is the one the caller divides by.
// rules: STN-17
// expect: stone: not silver (error): division by zero in 10 / x
// expect[esbmc]: stone: not silver (error): division by zero at
int use_zero(void) {
  int x;
  set(&x, 0);
  return 10 / x;
}
