// A function with internal linkage in a header is a function of each unit
// that includes it, with that unit's macros: left.cpp's divisor returns 1,
// right.cpp's 0. Each is proved on its own, and each caller against its
// own unit's divisor.

// rules: STN-94
// expect: silver
static int divisor() { return VALUE; }
