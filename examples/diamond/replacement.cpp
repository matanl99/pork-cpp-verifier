#include <pork/annotations.hpp>

int identity(int x) { return x; }

PORK_EQUIVALENT(identity)
int equivalent(int x) { return x ^ 0; }

PORK_EQUIVALENT(identity)
int different(int x) { return x == 42 ? 43 : x; }

PORK_EQUIVALENT(identity)
int narrower(int x) {
  PORK_PRE(x >= 0);
  return x;
}
