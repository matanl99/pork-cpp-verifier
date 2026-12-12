// SLV-19: a helper that only the invariant of a class template calls. The
// invariant is instantiated before clang looks for unused functions, so
// -Wunused-function says nothing (check_invariant_unused.py).
#include <pork/annotations.hpp>

static constexpr bool within(int v, int hi) { return v >= 0 && v <= hi; }

template <int Hi>
struct Bounded {
  int n = 0;
  PORK_INVARIANT(within(n, Hi));
};

int step(Bounded<10> b) {
  if (b.n < 10) b.n += 1;
  return b.n;
}
