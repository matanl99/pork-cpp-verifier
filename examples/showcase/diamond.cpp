// Diamond proves that a fast function returns what a plain reference
// returns, for every input the reference allows. PORK_EQUIVALENT names the
// reference; the proof compares both results, and a difference is an
// error with the input that shows it.
// Run from this directory (needs cbmc):
//   pork --diamond diamond.cpp -- -std=c++23 -I../../include
#include <pork/annotations.hpp>

// The reference: clear enough to review by reading it.
int clamp_byte(int x) {
  if (x < 0) return 0;
  if (x > 255) return 255;
  return x;
}

// A shortcut that is right for 0 to 255 only: Diamond reports the input
// -1, where it returns 255 and the reference returns 0.
PORK_EQUIVALENT(clamp_byte)
int clamp_byte_mask(int x) { return x & 255; }

// Fixed, still without branches: the same result as the reference for
// every int, so Diamond holds.
PORK_EQUIVALENT(clamp_byte)
int clamp_byte_fast(int x) {
  x &= ~(x >> 31);              // 0 when x is negative
  int above = (255 - x) >> 31;  // all ones when x > 255
  return (x | above) & 255;
}
