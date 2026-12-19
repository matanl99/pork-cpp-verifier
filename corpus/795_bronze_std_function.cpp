// BRZ-10: dependencies through a local std::function whose values are all
// seen in the function.
// std-trust: builtin

#include <functional>
#include <pork/annotations.hpp>

namespace through_function {

// rules: BRZ-10
// expect: stone
int seven(int) { return 7; }
// rules: BRZ-10
// expect: stone
int doubled(int v) { return 2 * v; }

// rules: BRZ-10
// expect: bronze: assuming
int bounded(int x, int factor) {
    PORK_DEPENDS_RESULT(x, factor);
    std::function<int(int)> f = [factor](int v) { return v > factor ? v : factor; };
    return f(x);
}

// rules: BRZ-10
// expect: stone: not bronze: the result depends on factor, which PORK_DEPENDS does not allow
// expect-violation
int bounded_without_factor(int x, int factor) {
    PORK_DEPENDS_RESULT(x);
    std::function<int(int)> f = [factor](int v) { return v > factor ? v : factor; };
    return f(x);
}

// rules: BRZ-10
// expect: stone: not bronze: the result depends on x, which PORK_DEPENDS does not allow
// expect-violation
int bounded_without_x(int x, int factor) {
    PORK_DEPENDS_RESULT(factor);
    std::function<int(int)> f = [factor](int v) { return v > factor ? v : factor; };
    return f(x);
}

// A copy of the callback keeps the copy of factor; the later change has no
// effect.
// rules: BRZ-10, BRZ-7
// expect: stone: not bronze: the assignment to 'factor' at line
// expect-violation
int copied(int x, int factor) {
    PORK_DEPENDS_RESULT(x, factor);
    std::function<int(int)> f = [factor](int v) { return v * factor; };
    auto g = f;
    // expect-warning: the assignment to 'factor' has no effect
    factor = 0;
    return g(x);
}

// rules: BRZ-10
// expect: bronze: assuming
int copied_once(int x, int factor) {
    PORK_DEPENDS_RESULT(x, factor);
    std::function<int(int)> f = [factor](int v) { return v * factor; };
    auto g = f;
    return g(x);
}

// The flag chooses the target.
// rules: BRZ-10
// expect: bronze: assuming
int switched(int x, int factor, bool flag) {
    PORK_DEPENDS_RESULT(x, factor, flag);
    std::function<int(int)> f = doubled;
    if (flag) f = [factor](int v) { return v + factor; };
    return f(x);
}

// rules: BRZ-10
// expect: stone: not bronze: the result depends on flag, which PORK_DEPENDS does not allow
// expect-violation
int switched_without_flag(int x, int factor, bool flag) {
    PORK_DEPENDS_RESULT(x, factor);
    std::function<int(int)> f = doubled;
    if (flag) f = [factor](int v) { return v + factor; };
    return f(x);
}

// A target that ignores its argument: no dependency on x.
// rules: BRZ-10
// expect: bronze: assuming
int ignoring(int x) {
    PORK_DEPENDS_RESULT();
    std::function<int(int)> f = seven;
    return f(x);
}

// rules: BRZ-10
// expect: bronze: assuming
int by_reference(int x, int factor) {
    PORK_DEPENDS_RESULT(x, factor);
    std::function<int(int)> f = [&factor](int v) { return v * factor; };
    return f(x);
}

// The calls write sum through the capture.
// rules: BRZ-10
// expect: bronze: assuming
int summed(int x, int y) {
    PORK_DEPENDS_RESULT(x, y);
    int sum = 0;
    std::function<void(int)> add = [&sum](int v) { sum += v; };
    add(x);
    add(y);
    return sum;
}

// rules: BRZ-10
// expect: stone: not bronze: the result depends on y, which PORK_DEPENDS does not allow
// expect-violation
int summed_without_y(int x, int y) {
    PORK_DEPENDS_RESULT(x);
    int sum = 0;
    std::function<void(int)> add = [&sum](int v) { sum += v; };
    add(x);
    add(y);
    return sum;
}

// An unknown target.
// rules: BRZ-10
// expect: stone: assuming dispatch std::function::operator()
int run(const std::function<int(int)>& f, int x) { return f(x); }

// rules: BRZ-10
// expect: stone: not bronze: flow not computed: call of 'through_function::run' with a std::function argument
// expect-violation
int through_run(int x, int factor) {
    PORK_DEPENDS_RESULT(x, factor);
    return run([factor](int v) { return v + factor; }, x);
}

}  // namespace through_function
