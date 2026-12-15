// BRZ-2, BRZ-7: the outputs where a call of a function of the program may
// throw. A caller that catches sees them as they are there, and a write
// after the call happens only when it did not throw: it depends on what
// decided that.
#include <stdexcept>

// flow: (none)
void check(bool c) {
  if (c) throw std::runtime_error("stop");
}

// flow: out <- a, c (always written)
void write_around(int& out, int a, bool c) {
  out = a;
  check(c);
  out = 0;
}

// The same value on every exit: no dependency on c.
// flow: out <- a (always written)
void write_before(int& out, int a, bool c) {
  out = a;
  check(c);
}

// flow: out <- a, c, out (maybe written)
void write_after(int& out, int a, bool c) {
  check(c);
  out = a;
}

// The callee may throw through another function.
// flow: (none)
void check_twice(bool c, bool d) {
  check(c);
  check(d);
}

// flow: out <- a, c, d (always written)
void write_around_twice(int& out, int a, bool c, bool d) {
  out = a;
  check_twice(c, d);
  out = 1;
}
