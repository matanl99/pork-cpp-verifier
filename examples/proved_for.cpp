#include <pork/annotations.hpp>
unsigned mul(unsigned short x, unsigned short y) {
  PORK_PROVED_FOR(y <= 10);
  PORK_POST(unsigned r, r == static_cast<unsigned>(x) * y);
  return (x & 255u) * y + (((x >> 8) * static_cast<unsigned>(y)) << 8);
}
unsigned inside(unsigned short x) { return mul(x, 5); }
unsigned outside(unsigned short x) { return mul(x, 42); }
