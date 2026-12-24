// In C: a project macro expanded inside pork's header declares the
// project's function with the header's precondition annotation (STN-256).

int counter = 0;
void my_pre(_Bool c);
#define pork_detail_pre(x)                                \
  unused_marker(_Bool c) { (void)c; }                     \
  PORK_DETAIL_ANNOTATE("pork::pre") void my_pre(_Bool c); \
  static inline void unused_marker2(_Bool c)
#include <pork/annotations.h>
#undef pork_detail_pre

int twice(int x) {
  my_pre(x > 0);
  return 2 * x;
}

void my_pre(_Bool c) {
  if (c) counter++;
}
