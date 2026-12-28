// STN-17, the out-pointer form in C++: as for the `T&` form, a scalar or a
// struct whose fields are all scalars, given as `&x` to a `T*` parameter
// that writes all of it first and uses the pointer only as `*out` and
// `out->f`. A caller that then reads only some fields needs only those
// written on every return (per part).

#include <cassert>

struct P {
  int x;
  int y;
};

// rules: STN-17
// expect: stone: requires non-null 'out'
void set(int* out) { *out = 5; }

// rules: STN-17
// expect: stone
int use_set() {
  int x;
  set(&x);
  return x;
}

// rules: STN-17, STN-15
// expect: stone: requires non-null 'out'
void init(P* out, int a) {
  out->x = a;
  out->y = a;
}

// rules: STN-17, STN-15
// expect: stone
int use_init(int a) {
  P p;
  init(&p, a);
  return p.y;
}

// rules: STN-17, STN-15
// expect: stone: requires non-null 'out'
void assign(P* out, P v) { *out = v; }

// rules: STN-17, STN-15
// expect: stone
int use_assign(P v) {
  P p;
  assign(&p, v);
  return p.x;
}

// rules: STN-17, STN-15
// expect: stone: requires non-null 'out'
void half(P* out) { out->x = 1; }

// Per part (STN-17): reads only p.x, which half writes on every return.
// rules: STN-17, STN-15
// expect: stone
int use_half() {
  P p;
  half(&p);
  return p.x;
}

// A virtual function is not followed, as for `T&`.
struct Base {
  virtual ~Base() = default;
  // rules: STN-17
  // expect: stone: requires non-null 'out'
  virtual void put(int* out) const { *out = 1; }
};

// rules: STN-17
// expect: not-stone: takes the address of local variable 'x' without initializer before it is assigned
int use_virtual(const Base& b) {
  int x;
  b.put(&x);
  return x;
}

// A failed assert does not return, in either form (T& and T *out), also
// for a static member function.
struct Checks {
  // rules: STN-17, STN-130
  // expect: stone
  static void to_ref(int a, int& e) {
    assert(a >= 0);
    e = a;
  }
  // rules: STN-17, STN-130
  // expect: stone: requires non-null 'e'
  static void to_pointer(int a, int* e) {
    assert(a >= 0);
    *e = a;
  }
};

// rules: STN-17
// expect: stone
int use_checks(int a) {
  int r;
  int p;
  Checks::to_ref(a, r);
  Checks::to_pointer(a, &p);
  return r + p;
}
