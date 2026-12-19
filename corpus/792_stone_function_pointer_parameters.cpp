// STN-223, BRZ-9: a function pointer parameter whose targets are the
// functions the calls in this unit give it.
// std-trust: builtin

#include <pork/annotations.hpp>

namespace by_parameter {

using Step = long (*)(long);

// rules: STN-203
// expect: stone
long twice(long v) { return 2 * v; }
// rules: STN-203
// expect: stone
long ten(long) { return 10; }
long outside(long v);

long* shared_cell;
// rules: STN-23
// expect: not-stone: uses variable 'by_parameter::shared_cell' with static storage
long reads_global(long v) { return *shared_cell + v; }

// rules: STN-223, BRZ-9
// expect: bronze: assuming function pointer 'f' of 'by_parameter::run' is 'by_parameter::ten' or 'by_parameter::twice'
long run(Step f, long v) {
    PORK_DEPENDS_RESULT(f, v);
    return f(v);
}

// The target changes the result: it is a dependency.
// rules: STN-223, BRZ-9
// expect: stone: not bronze: the result depends on f, which PORK_DEPENDS does not allow
// expect-violation
long run_without_f(Step f, long v) {
    PORK_DEPENDS_RESULT(v);
    return f(v);
}

// rules: STN-223, BRZ-9
// expect: bronze: assuming
long pass_on(Step f, long v) {
    PORK_DEPENDS_RESULT(f, v);
    return run(f, v);
}

// rules: STN-223, BRZ-9
// expect: bronze: assuming
long picked(long v, bool big) {
    PORK_DEPENDS_RESULT(v, big);
    Step f = twice;
    if (big) f = ten;
    return run(f, v);
}

// rules: STN-223, BRZ-9
// expect: stone: not bronze: the result depends on big, which PORK_DEPENDS does not allow
// expect-violation
long picked_without_condition(long v, bool big) {
    PORK_DEPENDS_RESULT(v);
    Step f = twice;
    if (big) f = ten;
    return run(f, v);
}

// rules: STN-223, BRZ-9
// expect: bronze: assuming
long named(long v) {
    PORK_DEPENDS_RESULT(v);
    return run(twice, v) + pass_on(ten, v) + run_without_f(twice, v);
}

// rules: STN-223
// expect: not-stone: 'f' is given something other than the name of a function by a call
long run_empty(Step f, long v) { return f(v); }
// rules: STN-223
// expect: not-stone: expression of type
long give_empty(long v) { return run_empty(nullptr, v); }

// rules: STN-223
// expect: not-stone: calls 'by_parameter::outside' with no definition
long run_outside(Step f, long v) { return f(v); }
// rules: STN-223
// expect: not-stone: calls 'by_parameter::outside' with no definition
long give_outside(long v) { return run_outside(outside, v); }

// rules: STN-223
// expect: not-stone: calls non-stone 'by_parameter::reads_global'
long run_global(Step f, long v) { return f(v); }
// rules: STN-223
// expect: not-stone: calls non-stone
long give_global(long v) { return run_global(reads_global, v); }

// Its address is taken: another caller could give it anything.
// rules: STN-223
// expect: not-stone: 'run_taken' is used other than to be called
long run_taken(Step f, long v) { return f(v); }
// rules: STN-223
// expect: not-stone: local variable 'g' has type
long take(long v) {
    long (*g)(Step, long) = run_taken;
    return g(twice, v);
}

// rules: STN-223
// expect: not-stone: 'f' is given no function by a call in this unit
long nobody_calls(Step f, long v) { return f(v); }

}  // namespace by_parameter
