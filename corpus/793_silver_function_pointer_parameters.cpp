// pork-args: --silver
// std-trust: builtin
//
// SLV-173: a function pointer parameter (STN-223) is proved for every
// function the unit's calls give it; each call passes the index of its own.

#include <cassert>
#include <pork/annotations.hpp>

namespace by_parameter_silver {

using Step = int (*)(int);

// rules: SLV-160
// expect: silver
int quarter(int v) { return v / 4; }
// rules: SLV-160
// expect: silver
int sixth(int v) { return v / 6; }
// rules: SLV-160
// expect: silver
int split(int v) {
    PORK_PRE(v != 0);
    return 48 / v;
}

// rules: SLV-173
// expect: silver: assuming function pointer 'f' of 'by_parameter_silver::run' is 'by_parameter_silver::quarter' or 'by_parameter_silver::sixth'
int run(Step f, int v) { return f(v); }

// rules: SLV-173
// expect: silver: assuming
int pass_on(Step f, int v) { return run(f, v); }

// rules: SLV-173
// expect: silver: assuming
int each_target(bool small) {
    Step f = quarter;
    if (small) f = sixth;
    int r = run(f, 24);
    assert(r == (small ? 4 : 6));
    return r + pass_on(sixth, 12);
}

// rules: SLV-173
// expect: stone: not silver: assertion 'r == 6'
int one_target_only(bool small) {
    Step f = quarter;
    if (small) f = sixth;
    int r = run(f, 24);
    assert(r == 6);
    return r;
}

// For every target and any v: split breaks its precondition at 0, so the
// function itself is not proved, whatever its callers pass.
// rules: SLV-173
// expect: stone: not silver: precondition of 'by_parameter_silver::split'
int guarded(Step f, int v) { return f(v); }

// rules: SLV-173
// expect: stone: not silver: precondition of 'by_parameter_silver::split'
int zero_in_one_branch(bool share) {
    Step f = quarter;
    if (share) f = split;
    return guarded(f, 0);
}

// With 8 both targets are fine: the caller is proved with its arguments.
// rules: SLV-173
// expect: silver: assuming
int nonzero_in_both(bool share) {
    Step f = quarter;
    if (share) f = split;
    return guarded(f, 8);
}

}  // namespace by_parameter_silver
