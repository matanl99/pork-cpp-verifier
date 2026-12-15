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

// In C a variable length array is the language's own, with the same
// run-time size.
// rules: STN-14
// expect: not-stone: local variable 'row' of type unsigned int[n] is a variable length array: its size is decided at run time; use an array of constant size with a bound
unsigned local_row(unsigned n) {
  unsigned row[n];
  row[0] = n;
  return row[0];
}
