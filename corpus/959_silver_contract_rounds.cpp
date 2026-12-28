// pork-args: --silver --unwind=4 --max-array-unwind=8 --vector-bound=2 --vector-growth=0
#include <pork/annotations.hpp>

// rules: SLV-81
// expect: silver
unsigned bothDirections(unsigned x, int n) {
  PORK_PRE(-4 <= n && n <= 4);
  if (n < 0) {
    for (int i = 0; i < -n; i++) x <<= 1;
  } else {
    for (int i = 0; i < n; ++i) x >>= 1;
  }
  return x;
}

// rules: SLV-81
// expect: silver
unsigned inclusive(unsigned x, int n) {
  PORK_PRE(7 > n);
  for (int i = 0; i <= n; ++i) x <<= 1;
  return x;
}

struct Buffer {
  int used;
  static constexpr int capacity = 8;

  // rules: SLV-81
  // expect: silver
  void trim() {
    PORK_PRE(0 <= used && used <= capacity);
    while (used > 0) --used;
  }
};

// rules: SLV-81
// expect: silver
unsigned copyCount(unsigned x, const Buffer& b) {
  PORK_PRE(b.used <= Buffer::capacity);
  for (int i = 0; i < b.used; ++i) x ^= 1;
  return x;
}

// rules: SLV-81
// expect: silver
unsigned alternative(unsigned x, int n) {
  PORK_PRE(n <= 4 || n == 7);
  for (int i = 0; i < n; ++i) x <<= 1;
  return x;
}

// rules: SLV-81
// expect: silver
unsigned beyondCap(unsigned x, int n) {
  PORK_PRE(n <= 9);
  for (int i = 0; i < n; ++i) x <<= 1;
  return x;
}

// The entry condition no longer bounds n; induction proves the loop for every n.
// rules: SLV-81
// expect: silver
unsigned changed(unsigned x, int n) {
  PORK_PRE(n <= 5);
  ++n;
  for (int i = 0; i < n; ++i) x <<= 1;
  return x;
}

// rules: SLV-81
// expect: stone: not silver: division by zero
int lastRound(int n) {
  PORK_PRE(n <= 5);
  int result = 0;
  for (int i = 0; i < n; ++i) result += 1 / (4 - i);
  return result;
}

// A stale entry bound must not displace a constant bound in the loop.
// rules: SLV-81
// expect: silver
unsigned replaced(unsigned x, int n) {
  PORK_PRE(n <= 4);
  n = 6;
  for (int i = 0; i < 6 && i < n; ++i) x ^= i;
  return x;
}

// The entry condition no longer bounds n; with the small vector bound
// induction still proves the loop for every n.
// rules: SLV-81
// expect: silver
unsigned grown(unsigned x, int n) {
  PORK_PRE(n <= 6);
  ++n;
  for (int i = 0; i < n; ++i) x ^= i;
  return x;
}
