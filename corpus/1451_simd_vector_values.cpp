// STN-269: GCC and clang vector types as value types. Their operations are
// those of the lanes: arithmetic, compares that give masks, shuffles,
// conversions and reductions over the lanes. Silver does not translate
// them yet (SLV-255).
typedef int v4i __attribute__((vector_size(16)));
typedef unsigned char v16u __attribute__((vector_size(16)));
typedef short v8s __attribute__((vector_size(16)));
typedef float v4f __attribute__((ext_vector_type(4)));
typedef double v4d __attribute__((vector_size(32)));
typedef long long v8l __attribute__((vector_size(64)));

// Arithmetic: element-wise operators, a scalar broadcast, compound assignment.
// rules: STN-269
// expect: stone
v4i madd(v4i a, v4i b, int s) { return a * s + b; }

// rules: STN-269
// expect: stone
v16u blend_bits(v16u a, v16u b, v16u m) { return (a & m) | (b & ~m); }

// rules: STN-269
// expect: stone
v4i shifted(v4i a, v4i b) {
  a += b;
  a <<= 1;
  return a >> b;
}

// rules: STN-269
// expect: stone
v4d scale(v4d a, double s) { return a * s - a / s; }

// Compares give a mask of 0 and -1; the conditional operator selects by it.
// rules: STN-269
// expect: stone
v4i lane_min(v4i a, v4i b) { return a < b ? a : b; }

// rules: STN-269
// expect: stone
v4i equal_mask(v4f a, v4f b) { return a == b; }

// Shuffles with constant lanes, and conversions.
// rules: STN-269
// expect: stone
v4i interleave(v4i a, v4i b) { return __builtin_shufflevector(a, b, 0, 4, 1, 5); }

// rules: STN-269
// expect: stone
v4i reversed_pick(v4i a, v4i b) { return __builtin_shufflevector(a, b, 7, 0, 5, 3); }

// The two-operand form picks lanes by a vector known only at run time.
// rules: STN-269
// expect: not-stone: __builtin_shufflevector with a vector of indices, which are not constants (STN-269)
v4i runtime_pick(v4i a, v4i indices) { return __builtin_shufflevector(a, indices); }

// rules: STN-269
// expect: stone
v8s narrow(v4i a, v4i b) {
  return __builtin_convertvector(__builtin_shufflevector(a, b, 0, 1, 2, 3, 4, 5, 6, 7), v8s);
}

// rules: STN-269
// expect: stone
v4f to_float(v4i a) { return __builtin_convertvector(a, v4f); }

// A cast between vectors of one size reads the bits (as bit_cast does).
// rules: STN-269
// expect: stone
v4i float_bits(v4f a) { return (v4i)a; }

// Reductions over the lanes, by element and by halving shuffles.
// rules: STN-269
// expect: stone
int lane_sum(v4i a) {
  int s = 0;
  for (int k = 0; k < 4; ++k) s += a[k];
  return s;
}

// rules: STN-269
// expect: stone
int halving_sum(v4i a) {
  v4i h = a + __builtin_shufflevector(a, a, 2, 3, 0, 1);
  h = h + __builtin_shufflevector(h, h, 1, 0, 3, 2);
  return h[0];
}

// rules: STN-269
// expect: stone
long long wide_max(v8l a) {
  long long m = a[0];
  for (int k = 1; k < 8; ++k)
    if (a[k] > m) m = a[k];
  return m;
}

// Elements are read and written by index; a vector is a field, an element
// of an array or a capture like any value.
// rules: STN-269
// expect: stone
v4i with_lane(v4i a, int k, int x) {
  a[k] = x;
  return a;
}

struct Halves {
  v4i lo;
  v4i hi;
};

// rules: STN-269
// expect: stone
int corner(const Halves& h) { return h.lo[0] + h.hi[3]; }

struct Table {
  v4i rows[2];
};

// rules: STN-269
// expect: stone
int table(const Table& t, int k) { return t.rows[1][k & 3]; }

// rules: STN-269
// expect: stone
int captured(v4i a) {
  auto at = [a](int k) { return a[k]; };
  return at(1);
}

// Not supported in this step: other lane counts and sizes, bool lanes.
typedef int v3i __attribute__((ext_vector_type(3)));
typedef int v2i __attribute__((vector_size(8)));
typedef bool v8b __attribute__((ext_vector_type(8)));

// rules: STN-269
// expect: not-stone: parameter 'a' has type v3i (a vector of 3 lanes, not a power of two, STN-269)
int three(v3i a) { return a[0]; }

// rules: STN-269
// expect: not-stone: parameter 'a' has type v2i (a vector of 8 bytes, not 16, 32 or 64, STN-269)
int eight_bytes(v2i a) { return a[0]; }

// rules: STN-269
// expect: not-stone: parameter 'a' has type v8b (a vector of _Bool: lanes are integers other than bool, float or double, STN-269)
int bool_lanes(v8b a) { return a[0]; }

// A shuffle lane -1 is undefined; a local is initialised where it is declared.
// rules: STN-269, STN-15
// expect: not-stone: __builtin_shufflevector with lane -1, which leaves the lane undefined (STN-15)
v4i undefined_lane(v4i a) { return __builtin_shufflevector(a, a, 0, -1, 1, 2); }

// rules: STN-269, STN-15
// expect: not-stone: local variable 'v' is not initialized
v4i uninitialised(int x) {
  v4i v;
  v[0] = x;
  return v;
}
