// pork-args: --silver
//
// SLV-161: local enumerations, namespace aliases, `using enum` and local
// classes are names and types; their member functions are callees.

#include <pork/annotations.hpp>

enum class Level { low, high };

// rules: SLV-161
// expect: silver
int level_code(Level level) {
  using enum Level;
  return level == high ? 2 : 1;
}

// rules: SLV-161
// expect: silver
int sign_class(int a) {
  enum Sign { negative, zero, positive };
  Sign s = a < 0 ? negative : a == 0 ? zero : positive;
  return s == positive ? 1 : s == zero ? 0 : -1;
}

namespace geometry::detail {
// rules: SLV-161
// expect: silver
inline int unit() { return 1; }
}  // namespace geometry::detail

// rules: SLV-161
// expect: silver
int unit_through_alias() {
  namespace gd = geometry::detail;
  return gd::unit();
}

// rules: SLV-161
// expect: silver
int doubled(int a) {
  PORK_PRE(a > -1000 && a < 1000);
  struct Pair {
    int first;
    // rules: SLV-161
    // expect: stone: not silver: arithmetic overflow
    int sum() const { return first + first; }
  };
  Pair p{a};
  return p.sum();
}

// rules: SLV-161
// expect: stone: not silver: precondition of 'counted(int)::Counter::add'
int counted(int a) {
  struct Counter {
    int total = 0;
    // rules: SLV-161
    // expect: silver
    void add(int x) {
      PORK_PRE(x > 0 && x < 100 && total < 1000);
      total += x;
    }
  };
  Counter c;
  c.add(a);
  return c.total;
}
