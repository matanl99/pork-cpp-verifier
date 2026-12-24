#include <array>
int do_loop(unsigned n) {
  int k = 0;
  unsigned i = 0;
  do { ++k; ++i; } while (i < n && i < 6);
  return 12 / (k - 4);
}
int nested(unsigned a, unsigned b) {
  int k = 0;
  for (unsigned i = 0; i < a && i < 4; ++i)
    for (unsigned j = 0; j < b && j < 4; ++j) k += 1;
  return 100 / (k - 9);
}
int range_for(unsigned x) {
  std::array<int, 4> a{1, 2, 3, 4};
  int s = 0;
  for (int v : a) s += v * int(x & 3u);
  return 9 / (s - 20);
}
int early(unsigned n) {
  for (unsigned i = 0; i < 8; ++i) {
    if (i == n) return 10 / int(i - n);
  }
  return 1;
}
int shifted(unsigned n) {
  unsigned m = 1;
  for (unsigned i = 0; i < (n & 7u); ++i) m <<= 1;
  return 64 / int(m - 32u);
}
int switched(unsigned n) {
  int k = 0;
  for (unsigned i = 0; i < 3; ++i) {
    switch ((n + i) % 3u) {
    case 0: k += 1; break;
    case 1: k += 2; break;
    default: k += 4;
    }
  }
  return 3 / (k - 7 + int(n % 2u));
}
int safe_loop(unsigned n) {
  int k = 1;
  for (unsigned i = 0; i < n && i < 10; ++i) ++k;
  return 100 / k;
}
