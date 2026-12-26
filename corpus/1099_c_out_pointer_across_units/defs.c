// The definitions. That they write all of `*out` before reading it goes
// with the facts to the callers in uses.c (STN-17, the out-pointer form).
#include "lib.h"

// rules: STN-17
// expect: stone: requires non-null 'out'
void set_one(int *out) { *out = 1; }

// rules: STN-17, STN-260
// expect: stone: requires non-null 'out'
void fill(struct P *out, int v) {
  out->x = v;
  out->y = v;
}

// rules: STN-17, STN-260
// expect: stone: requires non-null 'out'
void fill_half(struct P *out, int v) { out->x = v; }
