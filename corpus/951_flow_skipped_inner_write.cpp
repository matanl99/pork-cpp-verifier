// A write inside && or || or a branch of ?: may not happen: what is read
// afterwards depends on the condition that chose it (BRZ-3).

#include <pork/annotations.hpp>

// rules: BRZ-3, BRZ-6
// expect: stone: not bronze: the result depends on t, which PORK_DEPENDS does not allow
// expect-violation
int written_after_and(int x, bool t) {
  PORK_DEPENDS_RESULT(x);
  int z = 0;
  (void)(t && (z = x) > 0);
  return z;
}

// rules: BRZ-3, BRZ-6
// expect: stone: not bronze: the result depends on t, which PORK_DEPENDS does not allow
// expect-violation
int written_after_or(int x, bool t) {
  PORK_DEPENDS_RESULT(x);
  int z = 0;
  (void)(t || (z = x) > 0);
  return z;
}

// rules: BRZ-3, BRZ-6
// expect: stone: not bronze: the result depends on t, which PORK_DEPENDS does not allow
// expect-violation
int written_in_branch(int x, bool t) {
  PORK_DEPENDS_RESULT(x);
  int z = 0;
  int y = t ? (z = x) : 0;
  return z + y;
}

// rules: BRZ-3, BRZ-6
// expect: stone: not bronze: the result depends on t, which PORK_DEPENDS does not allow
// expect-violation
int incremented_after_and(int x, bool t) {
  PORK_DEPENDS_RESULT(x);
  int z = x;
  (void)(t && ++z > 0);
  return z;
}

// rules: BRZ-3, BRZ-6
// expect: stone: not bronze: the result depends on u, which PORK_DEPENDS does not allow
// expect-violation
int written_nested(int x, bool t, bool u) {
  PORK_DEPENDS_RESULT(x, t);
  int z = 0;
  (void)(t && (u || (z = x) > 0));
  return z;
}

// rules: BRZ-3
// expect: bronze
int written_declared(int x, bool t) {
  PORK_DEPENDS_RESULT(x, t);
  int z = 0;
  (void)(t && (z = x) > 0);
  return z;
}

// rules: BRZ-3
// expect: stone
int positive(int a) { return a > 0 ? 1 : 0; }

// rules: BRZ-3
// expect: stone: not bronze: flow not computed: a write inside &&, || or ?: whose condition calls a function
// expect-violation
int written_after_call(int x, int a) {
  PORK_DEPENDS_RESULT(x, a);
  int z = 0;
  (void)(positive(a) > 0 && (z = x) > 0);
  return z;
}
