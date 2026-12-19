// pork-args: --silver
// SLV-163: a method that gives int& into *this returns the place; the
// caller writes through it.
struct Pair {
  int a;
  int b;
  // rules: SLV-163, STN-76
  // expect: silver
  int& first() { return a; }
};

// rules: SLV-163, STN-76
// expect: silver
void set_first(Pair& p) { p.first() = 3; }
