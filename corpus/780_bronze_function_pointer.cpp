// BRZ-9: a call through a local function pointer whose targets are known
// (STN-203) has a flow: the result depends on what the result of each
// target may depend on, and on the pointer, whose value chose the target.

#include <pork/annotations.hpp>

namespace through_pointer {

using Step = long (*)(long);

// rules: STN-203
// expect: stone
long same(long v) { return v; }
// rules: STN-203
// expect: stone
long negated(long v) { return -v; }
// rules: STN-203
// expect: stone
long seven(long) { return 7; }

// rules: BRZ-9
// expect: bronze
long once(long v, long ignored) {
    PORK_DEPENDS_RESULT(v);
    Step f = same;
    return f(v);
}

// rules: BRZ-9
// expect: stone: not bronze: the result depends on v, which PORK_DEPENDS does not allow
// expect-violation
long once_wrong(long v, long ignored) {
    PORK_DEPENDS_RESULT(ignored);
    Step f = &same;
    return (*f)(v);
}

// rules: BRZ-9
// expect: bronze
long picked(long v, bool flip) {
    PORK_DEPENDS_RESULT(v, flip);
    Step f = same;
    if (flip) f = negated;
    return (*f)(v);
}

// The pointer's value comes from the condition: the result depends on it.
// rules: BRZ-9
// expect: stone: not bronze: the result depends on flip, which PORK_DEPENDS does not allow
// expect-violation
long picked_without_condition(long v, bool flip) {
    PORK_DEPENDS_RESULT(v);
    Step f = same;
    if (flip) f = &negated;
    return f(v);
}

// rules: BRZ-9
// expect: stone: not bronze: the result depends on v, which PORK_DEPENDS does not allow
// expect-violation
long picked_without_argument(long v, bool flip) {
    PORK_DEPENDS_RESULT(flip);
    Step f = same;
    if (flip) f = negated;
    return f(v);
}

// The only target ignores its argument.
// rules: BRZ-9
// expect: bronze
long ignores_argument(long v) {
    PORK_DEPENDS_RESULT();
    Step f = seven;
    return f(v);
}

// After `f = same;` the pointer no longer depends on flip; the stores
// before it reach nothing, which BRZ-7 reports as for any other variable.
// rules: BRZ-7, BRZ-9
// expect: stone: not bronze: the assignment to 'f' at line 88 has no effect (+2 more)
// expect-violation
long replaced(long v, bool flip) {
    PORK_DEPENDS_RESULT(v);
    // expect-warning: the initialisation of 'f' has no effect
    Step f = seven;
    // expect-warning: the condition has no effect
    // expect-warning: the assignment to 'f' has no effect
    if (flip) f = negated;
    f = same;
    return f(v);
}

// A target chosen by a condition is still read when the pointer is
// replaced after its call.
// rules: BRZ-9
// expect: bronze
long chosen_then_replaced(long v, bool flip) {
    PORK_DEPENDS_RESULT(v, flip);
    Step f = seven;
    if (flip) f = negated;
    long first = f(v);
    f = same;
    return first + f(v);
}

// rules: BRZ-9
// expect: bronze
int into_output(long v, long& out) {
    PORK_DEPENDS(out, v);
    Step f = negated;
    out = f(v);
    return 0;
}

// rules: BRZ-9
// expect: stone: not bronze: out depends on v, which PORK_DEPENDS does not allow
// expect-violation
int into_output_wrong(long v, long& out) {
    PORK_DEPENDS(out);
    Step f = negated;
    out = f(v);
    return 0;
}

}  // namespace through_pointer
