// The flow through a try block that handles a declared exit (BRZ-2,
// SLV-249): what decides that the call throws decides which handler
// output a caller sees.
#include <pork/annotations.hpp>
#include <stdexcept>

// rules: SLV-244
// expect: stone: assuming throws std::runtime_error
void check(bool fail) {
  PORK_THROWS_IF(std::runtime_error, true);
  if (fail) throw std::runtime_error("failed");
}

// rules: BRZ-2
// expect: bronze: assuming dispatch std::exception::~exception, throws std::runtime_error
int on_flag(bool flag, int detail) {
  PORK_DEPENDS_RESULT(flag);
  try {
    check(flag);
    return 0;
  } catch (const std::runtime_error&) {
    return 1;
  }
}

// rules: BRZ-2
// expect: stone: not bronze: the result depends on flag, which PORK_DEPENDS does not allow
// expect-violation
int on_detail(bool flag, int detail) {
  PORK_DEPENDS_RESULT(detail);
  try {
    check(flag);
    return 0;
  } catch (const std::runtime_error&) {
    return 1;
  }
}

// rules: BRZ-2
// expect: bronze: assuming dispatch std::exception::~exception, throws std::runtime_error
int on_flag_noexcept(bool flag, int detail) noexcept {
  PORK_DEPENDS_RESULT(flag);
  try {
    check(flag);
    return 0;
  } catch (const std::runtime_error&) {
    return 1;
  }
}

// rules: BRZ-2
// expect: stone: not bronze: the result depends on flag, which PORK_DEPENDS does not allow
// expect-violation
int on_detail_noexcept(bool flag, int detail) noexcept {
  PORK_DEPENDS_RESULT(detail);
  try {
    check(flag);
    return 0;
  } catch (const std::runtime_error&) {
    return 1;
  }
}

// The handler sees the value written before the try.
// rules: BRZ-2
// expect: bronze: assuming dispatch std::exception::~exception, throws std::runtime_error
int kept(bool flag, int detail) {
  PORK_DEPENDS_RESULT(flag, detail);
  int r = detail;
  try {
    check(flag);
    r = 0;
  } catch (...) {
  }
  return r;
}

// rules: BRZ-2
// expect: stone: not bronze: the result depends on detail, which PORK_DEPENDS does not allow
// expect-violation
int kept_without_detail(bool flag, int detail) {
  PORK_DEPENDS_RESULT(flag);
  int r = detail;
  try {
    check(flag);
    r = 0;
  } catch (...) {
  }
  return r;
}

// rules: SLV-244
// expect: stone: assuming throws std::runtime_error
int count(int n) {
  PORK_THROWS_IF(std::runtime_error, n < 0);
  if (n < 0) throw std::runtime_error("negative");
  return n;
}

// The call initializes a variable.
// rules: BRZ-2
// expect: bronze: assuming dispatch std::exception::~exception, throws std::runtime_error
int counted(int n, int fallback) {
  PORK_DEPENDS_RESULT(n);
  try {
    int c = count(n);
    return c;
  } catch (const std::runtime_error&) {
    return 0;
  }
}

// rules: BRZ-2
// expect: stone: not bronze: the result depends on fallback, which PORK_DEPENDS does not allow
// expect-violation
int counted_or(int n, int fallback) {
  PORK_DEPENDS_RESULT(n);
  try {
    int c = count(n);
    return c;
  } catch (const std::runtime_error&) {
    return fallback;
  }
}

// The try block in a branch.
// rules: BRZ-2
// expect: stone: not bronze: the result depends on flag, which PORK_DEPENDS does not allow
// expect-violation
int in_branch(bool flag, bool use) {
  PORK_DEPENDS_RESULT(use);
  if (use) {
    try {
      check(flag);
    } catch (...) {
      return 1;
    }
  }
  return 0;
}

// A write before the call in the block: not the form.
// rules: BRZ-3
// expect: stone: not bronze: flow not computed: try, catch or goto
// expect-violation
int write_first(bool flag, int detail) {
  PORK_DEPENDS_RESULT(flag, detail);
  int r = 0;
  try {
    r = detail;
    check(flag);
  } catch (...) {
    return r;
  }
  return 0;
}

// A second call that may throw: not the form.
// rules: BRZ-3
// expect: stone: not bronze: flow not computed: try, catch or goto
// expect-violation
int two_calls(bool flag, bool other) {
  PORK_DEPENDS_RESULT(flag, other);
  try {
    check(flag);
    check(other);
  } catch (...) {
    return 1;
  }
  return 0;
}
