#include <pork/annotations.hpp>

// Split the first factor into two halves. The identity can be expensive
// to prove for every pair of inputs at once.
unsigned split_product(unsigned short x, unsigned short y) {
  PORK_POST(unsigned r, r == static_cast<unsigned>(x) * y);
  const unsigned low = x & 255u;
  const unsigned high = x >> 8;
  return low * y + ((high * y) << 8);
}
