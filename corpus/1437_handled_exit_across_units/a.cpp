// A try block that handles the exit of a function another unit defines
// (b.cpp) or a trust file names (BRZ-2, SLV-249): what decides that the
// call throws decides which handler output a caller sees.
#include <pork/annotations.hpp>
#include <stdexcept>

void check(bool fail);
void outside(bool fail);  // in trust.txt, no definition: unknown flow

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

// What the trusted function reads decides, since its flow is unknown.
// rules: BRZ-2
// expect: stone: not bronze: the result depends on flag, which PORK_DEPENDS does not allow
// expect-violation
int outside_detail(bool flag, int detail) {
  PORK_DEPENDS_RESULT(detail);
  try {
    outside(flag);
    return 0;
  } catch (...) {
    return 1;
  }
}
