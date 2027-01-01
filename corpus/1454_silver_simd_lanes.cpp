// pork-args: --silver
// SLV-255: vector values in Silver, lane by lane. Integer lanes wrap;
// division, shifts, float-to-integer conversions and element indices are
// checked per lane; float lanes follow the float rules.
#include <pork/annotations.hpp>
typedef int v4i __attribute__((vector_size(16)));
typedef unsigned char v16u __attribute__((vector_size(16)));
typedef short v8s __attribute__((vector_size(16)));
typedef float v4f __attribute__((ext_vector_type(4)));
typedef long long v2l __attribute__((vector_size(16)));

// Arithmetic: integer lanes wrap, also 64-bit ones (a).
// rules: SLV-255
// expect: silver
v4i add(v4i a, v4i b) { return a + b; }

// rules: SLV-255
// expect: silver
v2l wide(v2l a, v2l b) { return a * b - b; }

// rules: SLV-255
// expect: silver
v4i negate(v4i a) { return -a; }

// rules: SLV-255
// expect: silver
v4i scaled(v4i a, int s) { return a * s; }

// (b) a lane of b that is 0, and the minimum divided by -1, also in lanes
// narrower than int.
// rules: SLV-255
// expect: stone: not silver (error):
v4i divide(v4i a, v4i b) { return a / b; }

// rules: SLV-255
// expect: stone: not silver (error): arithmetic overflow on signed division in a vector lane
v8s divide_short(v8s a, v8s b) {
  PORK_PRE(b[0] != 0 && b[1] != 0 && b[2] != 0 && b[3] != 0 && b[4] != 0 && b[5] != 0 && b[6] != 0 && b[7] != 0);
  return a / b;
}

// (c) a shift count out of range in a lane.
// rules: SLV-255
// expect: stone: not silver (error): shift count out of range in lane
v4i shifted(v4i a, v4i b) { return a << b; }

// rules: SLV-255
// expect: silver
v4i shifted_by_three(v4i a) { return a << 3; }

// (d) float lanes: a division by a lane that is 0.
// rules: SLV-255
// expect: stone: not silver (error):
v4f ratio(v4f a, v4f b) { return a / b; }

// (e) a float lane that does not fit the integer type.
// rules: SLV-255
// expect: stone: not silver (error): float-to-integer conversion out of range
v4i truncated(v4f a) { return __builtin_convertvector(a, v4i); }

// rules: SLV-255
// expect: silver
v4f widened(v4i a) { return __builtin_convertvector(a, v4f); }

// (f) an element index outside the lanes.
// rules: SLV-255
// expect: stone: not silver (error):
int element(v4i a, int k) { return a[k]; }

// rules: SLV-255
// expect: silver
v4i with_element(v4i a, int k, int x) {
  a[k & 3] = x;
  return a;
}

// Compares and masks, shuffles, the bits of another vector (g).
// rules: SLV-255
// expect: silver
v4i lane_min(v4i a, v4i b) { return a < b ? a : b; }

// rules: SLV-255
// expect: silver
v16u blend(v16u a, v16u b, v16u m) { return (a & m) | (b & ~m); }

// rules: SLV-255
// expect: silver
v4i interleave(v4i a, v4i b) { return __builtin_shufflevector(a, b, 0, 4, 1, 5); }

// rules: SLV-255
// expect: silver
v4i float_bits(v4f a) { return (v4i)a; }

// Reductions: halving shuffles wrap; a scalar sum is checked as a scalar.
// rules: SLV-255
// expect: silver
int halving_sum(v4i a) {
  v4i h = a + __builtin_shufflevector(a, a, 2, 3, 0, 1);
  h += __builtin_shufflevector(h, h, 1, 0, 3, 2);
  return h[0];
}

// rules: SLV-255
// expect: stone: not silver (error): arithmetic overflow on signed +
int scalar_sum(v4i a) {
  int s = 0;
  for (int k = 0; k < 4; ++k) s += a[k];
  return s;
}

// rules: SLV-255
// expect: silver
v4i listed(int x) {
  v4i v = {x, 1, 2, 3};
  return v;
}

// The conditional on a mask: a vector_size lane selects when it is not 0,
// an ext_vector_type lane when its high bit is set (as clang does).
typedef int e4i __attribute__((ext_vector_type(4)));
typedef unsigned e4u __attribute__((ext_vector_type(4)));

// rules: SLV-255
// expect: silver
int gnu_select() {
  PORK_POST(int r, r == 7);
  v4i m{1, 0, -1, 2}, a{7, 7, 7, 7}, b{9, 9, 9, 9};
  v4i c = m ? a : b;
  return c[0];
}

// rules: SLV-255
// expect: silver
int ext_select() {
  PORK_POST(int r, r == 9);
  e4i m{1, 0, -1, 2}, a{7, 7, 7, 7}, b{9, 9, 9, 9};
  e4i c = m ? a : b;
  return c[0];
}

// rules: SLV-255
// expect: stone: not silver (error):
int ext_select_wrong() {
  PORK_POST(int r, r == 7);
  e4i m{1, 0, -1, 2}, a{7, 7, 7, 7}, b{9, 9, 9, 9};
  e4i c = m ? a : b;
  return c[0];
}

// rules: SLV-255
// expect: silver
int ext_select_high() {
  PORK_POST(int r, r == 7);
  e4u m{0xffffffffu, 0, 1, 2};
  e4i a{7, 7, 7, 7}, b{9, 9, 9, 9};
  e4i c = m ? a : b;
  return c[0];
}

// rules: SLV-255
// expect: silver
int ext_select_compare(e4i x) {
  PORK_POST(int r, r == (x[0] < 3 ? 7 : 9));
  e4i a{7, 7, 7, 7}, b{9, 9, 9, 9};
  e4i c = x < 3 ? a : b;
  return c[0];
}
