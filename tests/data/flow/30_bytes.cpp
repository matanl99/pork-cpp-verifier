// STN-17, STN-39 (Bronze): memset över hela x är `x = c`, memcpy och memmove
// mellan hela objekt är `x = y`, också en omtolkning av bitar, och
// std::bit_cast ger ett värde ur sitt argument och inget annat.
#include <bit>
#include <cstring>

struct P { int x; int y; };

// flow: return <- c
int fill_byte(int c) {
  P p;
  std::memset(&p, c, sizeof p);
  return p.y;
}

// flow: return <- nothing
// flow: no effect: the initialisation of 'p' at line 19
int fill_zero(int c) {
  P p{c, c};
  std::memset(&p, 0, sizeof p);
  return p.x;
}

// flow: p <- c (always written)
void fill_out(P& p, int c) {
  std::memset(&p, c, sizeof p);
}

// flow: a <- b (always written)
void copy_out(P& a, const P& b) {
  std::memcpy(&a, &b, sizeof a);
}

// flow: return <- b
// flow: no effect: the initialisation of 'x' at line 37
int copy_local(int a, const P& b) {
  P x{a, a};
  std::memcpy(&x, &b, sizeof x);
  return x.x;
}

// flow: return <- b, c, n
int maybe_copy(bool c, int n, const P& b) {
  P x{n, n};
  if (c) std::memmove(&x, &b, sizeof x);
  return x.y;
}

// flow: return <- f
unsigned bits(float f) {
  unsigned u;
  std::memcpy(&u, &f, sizeof u);
  return u;
}

// flow: return <- u
float from_bits(unsigned u) { return std::bit_cast<float>(u); }
