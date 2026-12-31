// pork-args: --silver
// The standalone obligations are exercised by exit_proofs. Public
// verdicts must wait for call continuations and evidence (SLV-249).
#include <pork/annotations.hpp>
#include <stdexcept>

using Error = std::runtime_error;

// rules: SLV-244, SLV-245
// expect: stone: not silver
int count(int n) {
  PORK_THROWS_IF(Error, n < 0);
  PORK_POST(int r, r == n && r >= 0);
  if (n < 0) throw Error("negative");
  return n;
}

// rules: SLV-245
// expect: stone: not silver
int narrow(int n) {
  PORK_THROWS_IF(Error, n < -1);
  if (n < 0) throw Error("negative");
  return n;
}

// A base class would match a handler, but not the declared type.
// rules: SLV-245
// expect: stone: not silver
void derived() {
  PORK_THROWS_IF(Error, true);
  throw std::range_error("derived");
}

// rules: SLV-245
// expect: stone: not silver
void changed(int n) {
  PORK_THROWS_IF(Error, n < 0);
  n = -1;
  if (n < 0) throw Error("negative");
}

// rules: SLV-245
// expect: stone: not silver
int saved(int n) {
  PORK_THROWS_IF(Error, n < 0);
  if (n < 0) {
    n = 0;
    if (n == 0) throw Error("negative");
  }
  return n;
}

// rules: SLV-244
// expect: stone: not silver
int unsafe_guard(int n) {
  PORK_THROWS_IF(Error, 10 / n > 0);
  return n;
}

// The precondition applies even if it follows the declaration.
// rules: SLV-244, SLV-245
// expect: stone: not silver
int normal(int n) {
  PORK_THROWS_IF(Error, 10 / n > 0);
  PORK_PRE(n != 0);
  PORK_POST(int r, r == n);
  return n;
}

// rules: SLV-245
// expect: stone: not silver
int bad_post(int n) {
  PORK_THROWS_IF(Error, true);
  PORK_POST(int r, r >= 0);
  return n;
}

// rules: SLV-245
// expect: stone: not silver
[[noreturn]] void fail() {
  PORK_THROWS_IF(Error, true);
  throw Error("failure");
}

// rules: SLV-245
// expect: stone: not silver
int before(int n) {
  PORK_THROWS_IF(Error, n == 0);
  int result = 1 / n;
  if (n == 0) throw Error("zero");
  return result;
}

// rules: SLV-245
// expect: stone: not silver
int choice(int n) {
  PORK_THROWS_IF(Error, n < 0);
  return n < 0 ? throw Error("negative") : n;
}

// A local handler runs regardless of the permission to escape.
// rules: SLV-245, STN-175
// expect: stone: not silver
int caught(int n) {
  PORK_THROWS_IF(Error, false);
  PORK_POST(int r, r == 1);
  try {
    if (n == 0) throw Error("zero");
    return 1;
  } catch (const Error&) {
    return 1;
  }
}
