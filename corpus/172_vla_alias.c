/* Ett lokalt typalias med en VLA-gräns utvärderar gränsen när körningen når
   deklarationen (C17 6.7.8p3), även om typen aldrig används (STN-14). */

static unsigned visits;

// rules: STN-14
// expect: not-stone: local type alias 'Row' has a variable length array bound
unsigned declare_row(void) {
  typedef unsigned Row[1u + (++visits % 4u)];
  return 7;
}

// rules: STN-14
// expect: not-stone: local type alias 'RowPointer' has a variable length array bound
unsigned declare_row_pointer(unsigned n) {
  typedef unsigned (*RowPointer)[n];
  return n;
}

// rules: STN-14
// expect: stone
unsigned declare_fixed_row(void) {
  typedef unsigned Row[4];
  return 7;
}
