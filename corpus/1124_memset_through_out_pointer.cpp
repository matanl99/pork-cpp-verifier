// memset through an out pointer is not followed as a write of *out
// (STN-17, the out-pointer form); the reason names `*out = T{}`.
// std-trust: builtin
#include <cstring>

struct Pair {
  int a;
  int b;
};

// rules: STN-17
// expect: not-stone: memset through the pointer 'out' is not followed as a write of *out: write '*out = Pair{}', which sets the same zeros
void clear_pair(Pair* out) { std::memset(out, 0, sizeof(Pair)); }

// rules: STN-17
// expect: not-stone: memset through the pointer 'out' is not followed as a write of *out: write '*out = 0', which sets the same zeros
void clear_int(int* out) { std::memset(out, 0, sizeof *out); }

enum class Color { red, green };

// rules: STN-17
// expect: not-stone: memset through the pointer 'out' is not followed as a write of *out: write '*out = Color{}', which sets the same zeros
void clear_color(Color* out) { std::memset(out, 0, sizeof *out); }

// No hint where the named form would not set the same zeros or does not
// compile: a default member initializer, a constructor, an array.
struct Defaulted {
  int a = 5;
  int b;
};
struct Built {
  int a;
  // rules: STN-17
  // expect: stone
  Built() : a(7) {}
};

// rules: STN-17
// expect: not-stone: memset over something other than a whole local or reference parameter
void clear_defaulted(Defaulted* out) { std::memset(out, 0, sizeof *out); }

// rules: STN-17
// expect: not-stone: memset over something other than a whole local or reference parameter
void clear_built(Built* out) { std::memset(out, 0, sizeof *out); }

// rules: STN-17
// expect: not-stone: memset over something other than a whole local or reference parameter
void clear_row(int (*out)[4]) { std::memset(out, 0, sizeof *out); }

// rules: STN-17
// expect: stone: requires non-null 'out'
void zero_pair(Pair* out) { *out = Pair{}; }

// rules: STN-17
// expect: stone
int read_after_zero() {
  Pair p;
  zero_pair(&p);
  return p.b;
}
