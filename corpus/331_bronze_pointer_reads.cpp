// Bronze genom läsningar via observerande pekare. En pekarparameter som aldrig tilldelas pekar på det anroparen
// gav: läsningen beror på parametern (BRZ-2). En lokal pekare följs med sina
// möjliga mål (`&plats`, nullptr, `?:`): läsningen beror på målens värden när
// den sker, plus pekarens värde. Annat ger "read through a pointer".
// method_after_change var ett hål: q->get() räknades bara som pekaren q.

#include <pork/annotations.hpp>

struct S {
  int x;
  // rules: STN-1
  // expect: stone
  int get() const { return x; }
};

// rules: BRZ-2
// expect: bronze: requires non-null 'p'
int from_param(const int* p, int b) {
  PORK_DEPENDS_RESULT(p);
  static_cast<void>(b);
  return *p;
}

// rules: BRZ-2
// expect: stone: not bronze: the result depends on b, which PORK_DEPENDS does not allow
// expect-violation
int from_param_bad(const int* p, int b) {
  PORK_DEPENDS_RESULT(p);
  if (p == nullptr) return b;
  return *p;
}

// rules: BRZ-2
// expect: bronze
int field_of_param(const S* s, int b) {
  PORK_DEPENDS_RESULT(s);
  static_cast<void>(b);
  return s != nullptr ? s->x : 0;
}

// rules: BRZ-2
// expect: bronze
int choose(const int* p, const int* q, int b) {
  PORK_DEPENDS_RESULT(p, q);
  static_cast<void>(b);
  const int* r = p != nullptr ? p : q;
  return r != nullptr ? *r : 0;
}

// rules: BRZ-2
// expect: bronze
int local_target(int a, int b) {
  PORK_DEPENDS_RESULT(a);
  static_cast<void>(b);
  const int* q = &a;
  return *q;
}

// Målet ändras efter att pekaren tagits: läsningen ser det nya värdet.
// rules: BRZ-2
// expect: stone: not bronze: the result depends on b, which PORK_DEPENDS does not allow
// expect-violation
int target_changed(int a, int b) {
  PORK_DEPENDS_RESULT(a);
  int x = a;
  const int* q = &x;
  if (b > 0) x = b;
  return *q;
}

// rules: BRZ-2
// expect: bronze
int either(int a, int b, bool c) {
  PORK_DEPENDS_RESULT(a, b, c);
  const int* q = c ? &a : &b;
  return *q;
}

// rules: BRZ-2
// expect: stone: not bronze: the result depends on b, which PORK_DEPENDS does not allow
// expect-violation
int either_bad(int a, int b, bool c) {
  PORK_DEPENDS_RESULT(a, c);
  const int* q = c ? &a : &b;
  return *q;
}

// rules: BRZ-2
// expect: stone: not bronze: the result depends on b, which PORK_DEPENDS does not allow
// expect-violation
int method_after_change(int a, int b, int& out) {
  PORK_DEPENDS_RESULT(a);
  PORK_DEPENDS(out, a, b);
  S x{a};
  const S* q = &x;
  x.x = b;
  out = x.x;
  return q->get();
}

// rules: BRZ-3
// expect: stone: not bronze: flow not computed: read through a pointer
// expect-violation
int reference_to_target(int a, int b) {
  PORK_DEPENDS_RESULT(a, b);
  int x = a;
  const int* q = &x;
  const int& r = *q;
  x = b;
  return r;
}

// A `const T*` from a function of the program points into its arguments
// (STN-11): the targets are those arguments, *this or what a pointer
// argument points to.
struct Box {
  int v;
  int w;
  // rules: STN-11
  // expect: stone
  const int* first() const { return &v; }
};

// rules: STN-11
// expect: stone
const int* pick(const Box& b) { return &b.w; }

// rules: STN-11
// expect: stone
const int* same(const int* p) { return p; }

// rules: BRZ-2
// expect: bronze
int through_call(const Box& x, int b) {
  PORK_DEPENDS_RESULT(x);
  static_cast<void>(b);
  const int* q = pick(x);
  return q != nullptr ? *q : 0;
}

// rules: BRZ-2
// expect: bronze
int through_method(const Box& x, int b) {
  PORK_DEPENDS_RESULT(x);
  static_cast<void>(b);
  const int* q = x.first();
  return *q;
}

// rules: BRZ-2
// expect: bronze
int through_pointer_argument(const int* p, int b) {
  PORK_DEPENDS_RESULT(p);
  static_cast<void>(b);
  const int* q = same(p);
  return q != nullptr ? *q : 0;
}

// The read takes the target's value when it happens.
// rules: BRZ-2
// expect: stone: not bronze: the result depends on b, which PORK_DEPENDS does not allow
// expect-violation
int through_call_changed(int a, int b) {
  PORK_DEPENDS_RESULT(a);
  Box x{a, a};
  const int* q = pick(x);
  x.w = b;
  return *q;
}

// rules: BRZ-2
// expect: stone
int call_reseat(const Box& x, const Box& y) {
  // expect-warning: the initialisation of 'q' has no effect
  const int* q = pick(x);
  q = pick(y);
  return *q;
}
