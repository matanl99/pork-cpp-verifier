// BRZ-2: the conditions of the contract prologue, PORK_PRE and a leading
// assert, are no dependencies of the flow, with and without NDEBUG. An
// assert after another statement is an ordinary branch.

#include <cassert>
#include <pork/annotations.hpp>

namespace prologue {

// rules: BRZ-2
// expect: bronze
int scaled(int value, int factor) {
    assert(factor > 0);
    PORK_DEPENDS_RESULT(value, factor);
    return value * factor;
}

// rules: BRZ-2
// expect: bronze
int pick(int value, int limit) {
    assert(limit >= 0);
    PORK_DEPENDS_RESULT(value);
    return value;
}

// rules: BRZ-2
// expect: bronze
int pick_pre(int value, int limit) {
    PORK_PRE(limit >= 0);
    PORK_DEPENDS_RESULT(value);
    return value;
}

// Both parts of the condition, and an assert after the requirement.
// rules: BRZ-2
// expect: bronze
int pick_both(int value, int low, int high) {
    assert(low >= 0 && high > low);
    PORK_DEPENDS_RESULT(value);
    assert(high < 1000);
    return value;
}

// rules: BRZ-2
// expect: bronze
void store(int& out, int value, int limit) {
    PORK_DEPENDS(out, value);
    assert(limit != 0);
    out = value;
}

// After another statement the assert decides whether the return is
// reached.
// rules: BRZ-2
// expect: stone: not bronze: the result depends on limit, which PORK_DEPENDS does not allow
// expect-violation
int pick_late(int value, int limit) {
    PORK_DEPENDS_RESULT(value);
    const int kept = value;
    assert(limit >= 0);
    return kept;
}

}  // namespace prologue
