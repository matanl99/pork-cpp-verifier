// Inline functions defined in a header that several units include: a mark
// on a declaration in any one of them holds for the function (STN-45),
// whichever unit comes first. a.cpp marks `marked_in_a` pork::stone,
// b.cpp marks `marked_in_b`; trusted.cpp marks `trusted_in_t` pork::trusted.
#pragma once

// rules: STN-45
// expect-violation
// expect: not-stone
inline int marked_in_a() {
  static int state = 0;
  return ++state;
}

// rules: STN-45
// expect-violation
// expect: not-stone
inline int marked_in_b() {
  static int state = 0;
  return ++state;
}

// rules: STN-45
// expect: trusted
inline int trusted_in_t() {
  static int state = 0;
  return ++state;
}
