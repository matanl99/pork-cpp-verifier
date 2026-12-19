// STN-221: [[assume(e)]] is allowed when e is a pure condition; it is not
// evaluated.
// std-trust: builtin

#include <vector>

// rules: STN-221
// expect: stone
int halve(int a) {
  [[assume(a >= 0)]];
  return a / 2;
}

// rules: STN-221
// expect: stone
int both(int a, int b) {
  [[assume(a > 0), assume(b > 0)]];
  return a % 10 + b % 10;
}

// rules: STN-221
// expect: stone: assuming
int first_digit(const std::vector<int>& v) {
  [[assume(!v.empty())]];
  return v.empty() ? 0 : v[0] % 10;
}

// rules: STN-221, STN-20
// expect: not-stone: side effect inside expression: ++ (in an assumption, which is not evaluated, STN-221)
int counted(int a) {
  [[assume(++a > 0)]];
  return a;
}

// rules: STN-221, STN-17
// expect: not-stone: local variable 'x' may be read before it is assigned
int unassigned() {
  int x;
  [[assume(x > 0)]];
  x = 1;
  return x;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"halve", [] { return halve(8) == 4 ? 0 : 1; }},
               {"both", [] { return both(3, 4) == 7 ? 0 : 1; }},
               {"first_digit", [] { return first_digit({27}) == 7 ? 0 : 1; }})
#endif
