struct Pair {
  int x;
  int y;
};
// A small value that is not written in the code.
int countdown(int n) {
  if (n < 0 || n > 20) return 0;
  int s = 0;
  while (n > 0) {
    s += n;
    --n;
  }
  return 5 / (s - 55);
}
// Two inputs with different constants.
int pair(int a, int b) {
  if (a == 421 && b == 977) return 1 / (a - 421);
  return 0;
}
// Three values, two of them fields.
int triple(Pair p, int c) {
  if (p.x == 5 && p.y == 9) return 6 / (c - 7);
  return 0;
}
// Boundaries of the type.
int low_short(short s) { return 10 / (s + 32768); }
int high_byte(unsigned char c) { return 3 / (c - 255); }
long next(long x) { return x + 1; }
long below(long x) { return x - 1; }
long negate(long x) { return -x; }
int wrap(unsigned long u) { return 5 / int((u + 1u) % 3u == 0u ? u + 1u : 1u); }
// Next to a constant, and next to a computed power of two.
int past(int x) {
  if (x <= 1000) return 0;
  return 8 / (x - 1001);
}
int power(unsigned x) { return 9 / int(x - (1u << 12) - 1u); }
int safe_bounds(int x) { return (x & 1023) + 1; }
