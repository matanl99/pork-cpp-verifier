#include <pork/annotations.hpp>
unsigned safe(unsigned x) {
  PORK_POST(unsigned r, r <= 255u);
  return x & 255u;
}
// More inputs than the search samples.
int unsupported(int a, int b, int c, int d, int e, int f, int g, int h, int i, int j, int k, int l, int m) {
  return a / ((b & 1) + (c & 1) + (d & 1) + (e & 1) + (f & 1) + (g & 1) + (h & 1) + (i & 1) + (j & 1) + (k & 1) +
              (l & 1) + (m & 1));
}
int rare(unsigned x) {
  PORK_POST(int r, r != 1);
  return x == 123456789u;
}
int signed_input(int x) { return 100 / (x + 1); }
