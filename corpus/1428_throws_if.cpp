// pork-args: --silver
// The declared exceptional exit is recognized in Stone. Until Silver can
// preserve both paths it must refuse a normal-only proof (SLV-244).
#include <pork/annotations.hpp>
#include <stdexcept>

using Error = std::runtime_error;

// rules: SLV-244, STN-83, STN-256
// expect: stone: not silver (not supported yet): Silver does not handle declared exceptional exits
int count(int n) {
  PORK_THROWS_IF(Error, n < 0);
  PORK_POST(int r, r == n && r >= 0);
  if (n < 0) throw std::runtime_error("negative");
  return n;
}

// A declaration cannot make the otherwise reachable throw disappear.
// rules: SLV-244, SLV-43
// expect: stone: not silver
int unhandled(int n) {
  return count(n);
}

// rules: SLV-244
// expect: stone: not silver (not supported yet): Silver does not handle declared exceptional exits
void permitted(bool flag) {
  PORK_PRE(flag);
  PORK_THROWS_IF(std::length_error, true);
}

// A bad guard still needs a proof even in a function that never throws.
// rules: SLV-244
// expect: stone: not silver
int guard_not_proved(int n) {
  PORK_THROWS_IF(Error, 1 / n > 0);
  return n;
}

// rules: SLV-244
// expect: not-stone: only one PORK_THROWS_IF
int twice(int x) {
  PORK_THROWS_IF(Error, x < 0);
  PORK_THROWS_IF(Error, x > 0);
  return x;
}

// rules: SLV-244
// expect: not-stone: PORK_THROWS_IF must come before
int late(int x) {
  x = 1;
  PORK_THROWS_IF(Error, x == 0);
  return x;
}

// The operand is unevaluated. It is still outside the prologue.
// rules: SLV-244
// expect: not-stone: PORK_THROWS_IF must come before
bool misplaced() {
  return noexcept(PORK_THROWS_IF(Error, true));
}

constexpr int threshold = 3;

// rules: SLV-244, BRZ-1
// expect: bronze: not silver
bool allowed(int n, bool enable) {
  PORK_THROWS_IF(Error, enable && n < threshold);
  PORK_DEPENDS_RESULT(n);
  return n > threshold;
}

// rules: SLV-244
// expect: not-stone: PORK_THROWS_IF requires a pure boolean guard
int non_boolean(int n) {
  PORK_THROWS_IF(Error, n);
  return n;
}

// rules: SLV-244
// expect: not-stone: PORK_THROWS_IF requires a potentially throwing function
int nonthrowing(int x) noexcept {
  PORK_THROWS_IF(Error, x < 0);
  return x;
}

// rules: SLV-244
// expect: not-stone: PORK_THROWS_IF requires integer or bool parameters by value
int reference(const int& x) {
  PORK_THROWS_IF(Error, x < 0);
  return x;
}

// rules: SLV-244
// expect: not-stone: PORK_THROWS_IF requires an integer, bool or void return
double floating(int x) {
  PORK_THROWS_IF(Error, x < 0);
  return x;
}

struct Member {
  // A const method may declare an exit (SLV-244); Silver declines it as
  // it does a free function's.
  // rules: SLV-244
  // expect: stone: not silver (not supported yet): Silver does not handle declared exceptional exits (PORK_THROWS_IF) yet
  int f(int n) const {
    PORK_THROWS_IF(Error, n < 0);
    return n;
  }
};

// rules: SLV-244, STN-83
// expect: not-stone: PORK_THROWS_IF requires a standard exception type
int broad(int x) {
  PORK_THROWS_IF(std::exception, x < 0);
  return x;
}

// rules: SLV-244
// expect: not-stone: PORK_THROWS_IF requires a pure boolean guard
int written(int x) {
  PORK_THROWS_IF(Error, ++x > 0);
  return x;
}

// rules: SLV-244
// expect: silver
bool negative(int x) { return x < 0; }

// Even a call in the right operand is not a guard input.
// rules: SLV-244
// expect: not-stone: PORK_THROWS_IF requires a pure boolean guard
int hidden(int x) {
  PORK_THROWS_IF(Error, x >= 0 || negative(x));
  return x;
}

// rules: SLV-244
// expect: not-stone: PORK_THROWS_IF requires a pure boolean guard
int nested(int x) {
  PORK_THROWS_IF(Error, PORK_OLD(x) < 0);
  return x;
}

// rules: SLV-244
// expect: not-stone: PORK_THROWS_IF requires a function other than main
int main() {
  PORK_THROWS_IF(Error, true);
  return 0;
}
