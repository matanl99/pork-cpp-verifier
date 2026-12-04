// HJ1 i C: det efter kommat i `assert(c), resten;` granskas (granskning 2026-12-04).
#include <assert.h>
int g_count = 0;
// rules: STN-49
// expect: not-stone
int comma_global_c(int x) {
  assert(x > 0), ++g_count;
  return x;
}
// rules: STN-49
// expect: stone
int plain_c(int x) {
  assert(x > 0);
  return x;
}
