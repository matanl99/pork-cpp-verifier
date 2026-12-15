// BRZ-2, BRZ-7: a throw is an exit too. A caller that catches the exception
// sees the output parameters as they are where it is thrown, by a throw of
// the function or by a call of a function of the program that may throw;
// a write after such a throw or call happens only when it did not throw.

// std-trust: builtin
#include <pork/annotations.hpp>
#include <stdexcept>

namespace throwexits {

// rules: STN-83
// expect: stone: assuming
void check(bool c) {
    if (c) throw std::runtime_error("stop");
}

// The caller that catches sees out == a.
// rules: BRZ-2
// expect: stone: not bronze: out depends on a, which PORK_DEPENDS does not allow
// expect-violation
void reset_unless(int& out, int a, bool c) {
    PORK_DEPENDS(out, c);
    out = a;
    if (c) throw std::runtime_error("stop");
    out = 0;
}

// The same through a call that may throw.
// rules: BRZ-2
// expect: stone: not bronze: out depends on a, which PORK_DEPENDS does not allow
// expect-violation
void reset_unless_checked(int& out, int a, bool c) {
    PORK_DEPENDS(out, c);
    out = a;
    check(c);
    out = 0;
}

// rules: BRZ-2
// expect: bronze: assuming
void reset_unless_allowed(int& out, int a, bool c) {
    PORK_DEPENDS(out, a, c);
    out = a;
    check(c);
    out = 0;
}

// Checked first: when it throws, out keeps its entry value.
// rules: BRZ-2
// expect: stone: not bronze: out depends on out, which PORK_DEPENDS does not allow
// expect-violation
void store_checked(int& out, int a, bool c) {
    PORK_DEPENDS(out, a, c);
    check(c);
    out = a;
}

// rules: BRZ-2
// expect: bronze: assuming
void store_checked_allowed(int& out, int a, bool c) {
    PORK_DEPENDS(out, out, a, c);
    check(c);
    out = a;
}

}  // namespace throwexits

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"throwexits::reset_unless", [] {
       int out = -1;
       try {
           throwexits::reset_unless(out, 7, true);
       } catch (const std::exception&) {
       }
       return out == 7 ? 0 : 1;
     }},
    {"throwexits::store_checked", [] {
       int out = -1;
       try {
           throwexits::store_checked(out, 7, true);
       } catch (const std::exception&) {
       }
       return out == -1 ? 0 : 1;
     }})
#endif
