// The definitions. Each one either checks the pointer for null or requires
// it non-null (STN-112).
#include "lib.hpp"

// rules: STN-112
// expect: stone
int level_or_zero(const Gauge* g) { return g != nullptr ? g->level : 0; }

// rules: STN-112
// expect: stone
void raise_if_any(Gauge* g) {
  if (g != nullptr) ++g->level;
}

// rules: STN-112
// expect: stone: requires non-null 'g'
int level_unchecked(const Gauge* g) { return g->level; }

// The requirement of a function in the same unit becomes this one's.
// rules: STN-112
// expect: stone: requires non-null 'g'
int level_through(const Gauge* g) { return level_unchecked(g) + 1; }
