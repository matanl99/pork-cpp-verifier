// PORK_POST(T r, cond) with a condition that does not use r: no
// -Wunused-parameter from the macro, when pork runs and in an ordinary
// build. The one real unused parameter (y in unused_y) still gets it.
#include <optional>
#include <pork/annotations.hpp>

int unused_y(int x, int y) { return x; }

std::optional<int> named_not_used(int x) {
  PORK_POST(std::optional<int> r, true);
  return x;
}

int unnamed(int x) {
  PORK_POST(int, x > 0);
  return x;
}

int named_used(int x) {
  PORK_POST(int r, r == x);
  return x;
}

void no_result(int x) { PORK_POST(void, x > 0); }

template <class T>
T in_template(T a) {
  PORK_POST(T r, true);
  return a;
}

int use() { return in_template(3); }
