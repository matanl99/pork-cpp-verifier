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
// expect: bronze
static long run(Step f, long v) {
    PORK_DEPENDS_RESULT(f, v);
    return f(v);
}

// The target changes the result: it is a dependency.
// rules: STN-223, BRZ-9
// expect: stone: not bronze: the result depends on f, which PORK_DEPENDS does not allow
// expect-violation
static long run_without_f(Step f, long v) {
    PORK_DEPENDS_RESULT(v);
    return f(v);
}

// rules: STN-223, BRZ-9
// expect: bronze
static long pass_on(Step f, long v) {
    PORK_DEPENDS_RESULT(f, v);
    return run(f, v);
}

// rules: STN-223, BRZ-9
// expect: bronze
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
// expect: bronze
long named(long v) {
    PORK_DEPENDS_RESULT(v);
    return run(twice, v) + pass_on(ten, v) + run_without_f(twice, v);
}

// rules: STN-223
// expect: not-stone: 'f' is given something other than the name of a function by a call
static long run_empty(Step f, long v) { return f(v); }
// rules: STN-223
// expect: not-stone: expression of type
long give_empty(long v) { return run_empty(nullptr, v); }

// rules: STN-223
// expect: not-stone: calls 'by_parameter::outside' with no definition
static long run_outside(Step f, long v) { return f(v); }
// rules: STN-223
// expect: not-stone: calls non-stone 'by_parameter::run_outside'
long give_outside(long v) { return run_outside(outside, v); }

// rules: STN-223
// expect: not-stone: calls non-stone 'by_parameter::reads_global'
static long run_global(Step f, long v) { return f(v); }
// rules: STN-223
// expect: not-stone: calls non-stone
long give_global(long v) { return run_global(reads_global, v); }

// Its address is taken: another caller could give it anything.
// rules: STN-223
// expect: not-stone: 'run_taken' is used other than to be called
static long run_taken(Step f, long v) { return f(v); }
// rules: STN-223
// expect: not-stone: local variable 'g' has type
long take(long v) {
    long (*g)(Step, long) = run_taken;
    return g(twice, v);
}

// rules: STN-223
// expect: not-stone: 'f' is given no function by a call in this unit
static long nobody_calls(Step f, long v) { return f(v); }

}  // namespace by_parameter

// An anonymous namespace gives internal linkage as static does.
namespace {

using Op = int (*)(int);

// rules: STN-203
// expect: stone
int half(int x) { return x / 2; }
// rules: STN-203
// expect: stone
int third(int x) { return x / 3; }

// rules: STN-223
// expect: stone
int apply(Op op, int x) { return op(x); }

}  // namespace

// rules: STN-223
// expect: stone
int both(int x) { return apply(half, x) + apply(third, x); }

// External linkage: another file may call it with another function.
// rules: STN-223
// expect: not-stone: 'op' is a parameter of 'apply_outside', which another file may call with other functions: make it static or put it in an anonymous namespace
int apply_outside(Op op, int x) { return op(x); }
// rules: STN-223
// expect: not-stone: function name as an argument of a user function
int give_outside_linkage(int x) { return apply_outside(half, x); }

