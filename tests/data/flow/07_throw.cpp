// A throw (STN-83) is an exit too (BRZ-2, BRZ-7): a caller that catches the
// exception sees the outputs as they are there.
#include <stdexcept>

// x decides whether the function returns. When it throws, out keeps its
// entry value: out may keep it.
// flow: out <- a, out, x (maybe written)
void write_after_check(int x, int a, int& out) {
  if (x < 0) throw std::length_error("negative");
  out = a;
}

// The write comes before the throw: out is written on every exit.
// flow: return <- x
// flow: out <- x (always written)
int write_before(int x, int& out) {
  out = x;
  if (x > 9) throw std::out_of_range("too big");
  return x;
}

// No normal return; out is written where it throws.
// flow: return <- nothing
// flow: out <- x (always written)
int never_returns(int x, int& out) {
  out = x;
  throw std::runtime_error("always");
}
