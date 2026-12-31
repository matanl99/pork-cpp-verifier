// pork-args: --silver
// std-trust: builtin
// The internal proof tests check these paths before publication of
// the exceptional clauses (SLV-249).
#include <pork/annotations.hpp>
#include <stdexcept>
#include <string>

using Error = std::runtime_error;

// rules: SLV-246
// expect: stone: not silver
int count(int n) {
  PORK_THROWS_IF(Error, n < 0);
  PORK_POST(int r, r == n && r >= 0);
  if (n < 0) throw Error("negative");
  return n;
}

// Permission alone does not exclude a negative normal result.
// rules: SLV-246
// expect: stone: not silver
int weak(int n) {
  PORK_THROWS_IF(Error, n < 0);
  PORK_POST(int r, r == n);
  return n;
}

// rules: SLV-246, SLV-247
// expect: stone: not silver
int caught(int n) {
  PORK_POST(int r, r >= 0);
  try {
    return count(n);
  } catch (const Error&) {
    return 0;
  }
}

// rules: SLV-246
// expect: stone: not silver
int weak_caller(int n) {
  PORK_POST(int r, r >= 0);
  try {
    return weak(n);
  } catch (const Error&) {
    return 0;
  }
}

// rules: SLV-246
// expect: stone: not silver
int restricted(int n) {
  PORK_PRE(n >= 0);
  return count(n);
}

// rules: SLV-246, SLV-247
// expect: stone: not silver
int forward(int n) {
  PORK_THROWS_IF(Error, n < 0);
  return count(n);
}

// rules: SLV-247
// expect: stone: not silver
int too_narrow(int n) {
  PORK_THROWS_IF(Error, n < -1);
  return count(n);
}

// A caller cannot repair a failed dependency.
// rules: SLV-246
// expect: stone: not silver
int cannot_repair(int n) {
  try {
    return too_narrow(n);
  } catch (...) {
    return 0;
  }
}

// rules: SLV-247
// expect: stone: not silver
int uncaught(int n) noexcept {
  return count(n);
}

// The second handler is unreachable even though it also matches.
// rules: SLV-247
// expect: stone: not silver
int ordered(int n) {
  PORK_POST(int r, r >= 0);
  try {
    return count(n);
  } catch (const Error&) {
    return 0;
  } catch (const std::exception&) {
    return -1;
  }
}

// rules: SLV-247
// expect: stone: not silver
int wrong_handler(int n) {
  try {
    return count(n);
  } catch (const std::logic_error&) {
    return 1;
  }
}

// rules: SLV-247
// expect: stone: not silver
int nested(int n) {
  PORK_POST(int r, r >= 0);
  try {
    try {
      const int value = count(n);
      return value;
    } catch (const std::logic_error&) {
      return -1;
    }
  } catch (const std::exception&) {
    return 0;
  }
}

// The normal postcondition of count must not hide this path.
// rules: SLV-246, SLV-247
// expect: stone: not silver
int bad_handler(int n) {
  try {
    return count(n);
  } catch (...) {
    return 1 / (n + 1);
  }
}

// rules: SLV-246, SLV-248
// expect: stone: not silver
int once(int n) {
  PORK_PRE(n >= 0 && n < 100);
  PORK_POST(int r, r == PORK_OLD(n) + 1);
  count(n++);
  return n;
}

// rules: SLV-245, SLV-247
// expect: stone: not silver
[[noreturn]] void stop() {
  PORK_THROWS_IF(Error, true);
  throw Error("stop");
}

// rules: SLV-246, SLV-247
// expect: stone: not silver
int conditional_stop(int n) {
  PORK_THROWS_IF(Error, n < 0);
  PORK_POST(int r, r >= 0);
  if (n < 0) stop();
  return n;
}

// rules: SLV-247
// expect: stone: not silver
int main() {
  return count(-1);
}

// rules: SLV-246
// expect: stone: not silver
int bounded(int n) {
  PORK_PRE(n < 10);
  PORK_THROWS_IF(Error, n < 0);
  if (n < 0) throw Error("negative");
  return n;
}

// The handler cannot excuse a violated precondition.
// rules: SLV-246
// expect: stone: not silver
int outside(int n) {
  try {
    return bounded(n);
  } catch (...) {
    return 0;
  }
}

// rules: SLV-248
// expect: stone: not silver
int complex_use(int n) {
  return count(n) + 1;
}

// rules: SLV-248
// expect: stone: not silver
int cleanup(int n) {
  std::string text("local");
  const int value = count(n);
  return text.empty() ? 0 : value;
}
