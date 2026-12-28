// memset through an out pointer (`memset(out, 0, sizeof *out)`) is not
// followed as a write of *out (STN-17, the out-pointer form). The reason
// names the assignment that writes the same zeros and is followed.
// std-trust: builtin
#include <string.h>

struct Pair {
  int a;
  int b;
};

// rules: STN-17
// expect: not-stone: memset through the pointer 'out' is not followed as a write of *out: write '*out = (struct Pair){0}', which sets the same zeros
void clear_pair(struct Pair *out) { memset(out, 0, sizeof *out); }

// rules: STN-17
// expect: not-stone: memset through the pointer 'out' is not followed as a write of *out: write '*out = (struct Pair){0}', which sets the same zeros
void clear_pair_type(struct Pair *out) { memset(out, 0, sizeof(struct Pair)); }

// rules: STN-17
// expect: not-stone: memset through the pointer 'out' is not followed as a write of *out: write '*out = 0', which sets the same zeros
void clear_int(int *out) { memset(out, 0, sizeof *out); }

enum level { low, high };

// rules: STN-17
// expect: not-stone: memset through the pointer 'out' is not followed as a write of *out: write '*out = 0', which sets the same zeros
void clear_level(enum level *out) { memset(out, 0, sizeof *out); }

// An array is not assignable: no hint.
// rules: STN-17
// expect: not-stone: memset over something other than a whole local or reference parameter
void clear_row(int (*out)[4]) { memset(out, 0, sizeof *out); }

// The form it names.
// rules: STN-17
// expect: stone: requires non-null 'out'
void zero_pair(struct Pair *out) { *out = (struct Pair){0}; }

// rules: STN-17
// expect: stone
int read_after_zero(void) {
  struct Pair p;
  zero_pair(&p);
  return p.a + p.b;
}

// Not zero, or not the whole object: no hint.
// rules: STN-17
// expect: not-stone: memset over something other than a whole local or reference parameter
void fill_pair(struct Pair *out) { memset(out, 1, sizeof *out); }

// rules: STN-17
// expect: not-stone: memset over something other than a whole local or reference parameter
void half_pair(struct Pair *out) { memset(out, 0, sizeof(int)); }
