// pork-args: --silver
// std-trust: builtin
//
// SLV-174: a local std::function whose values are all seen in the function:
// the index of the target it holds (none: empty), and the captures of each
// lambda target as taken at the conversion.

#include <algorithm>
#include <cassert>
#include <functional>
#include <numeric>
#include <vector>
#include <pork/annotations.hpp>

namespace local_function {

// rules: SLV-174
// expect: silver
int half(int x) { return x / 2; }
// rules: SLV-174
// expect: silver
int third(int x) { return x / 3; }
// rules: SLV-174
// expect: silver
int split(int x) {
    PORK_PRE(x != 0);
    return 60 / x;
}
// rules: SLV-174
// expect: silver
int tens(int x) { return x % 100 / 10; }

// rules: SLV-174
// expect: silver: assuming
int picked(int x, bool flag) {
    std::function<int(int)> op = half;
    if (flag) op = third;
    int y = op(x);
    assert(y == (flag ? x / 3 : x / 2));
    return y;
}

// The later assignment replaces the target.
// rules: SLV-174
// expect: silver: assuming
int later_wins(int x) {
    // expect-warning: the initialisation of 'op' has no effect
    std::function<int(int)> op = half;
    op = third;
    int y = op(x);
    assert(y == x / 3);
    return y;
}

// rules: SLV-174
// expect: stone: not silver: assertion 'y == x / 2'
int old_target_assumed(int x) {
    // expect-warning: the initialisation of 'op' has no effect
    std::function<int(int)> op = half;
    op = third;
    int y = op(x);
    assert(y == x / 2);
    return y;
}

// A lambda without captures, and the free function it equals.
// rules: SLV-174
// expect: silver: assuming
int lambda_like_function(int x) {
    std::function<int(int)> by_lambda = [](int n) { return n / 2; };
    std::function<int(int)> by_name = half;
    int a = by_lambda(x);
    int b = by_name(x);
    assert(a == b);
    return a;
}

// A copy capture keeps the value at the conversion; a copy of the
// std::function keeps it too.
// rules: SLV-174
// expect: silver: assuming
int copied_factor(int n, int factor) {
    PORK_PRE(n >= 0 && n <= 100 && factor >= 1 && factor <= 10);
    std::function<int(int)> op = [factor](int k) { return k * factor; };
    // expect-warning: the assignment to 'factor' has no effect
    factor = 0;
    auto copy = op;
    int y = copy(n);
    int z = op(n);
    assert(y >= 0 && y <= 1000);
    assert(y == z);
    return y;
}

// rules: SLV-174
// expect: stone: not silver: assertion 'y == 0'
int copied_factor_changed(int n, int factor) {
    PORK_PRE(n >= 1 && n <= 100 && factor >= 1 && factor <= 10);
    std::function<int(int)> op = [factor](int k) { return k * factor; };
    // expect-warning: the assignment to 'factor' has no effect
    factor = 0;
    int y = op(n);
    assert(y == 0);
    return y;
}

// A reference capture reads the variable at the call.
// rules: SLV-174
// expect: silver: assuming
int referenced_factor_changed(int n, int factor) {
    PORK_PRE(n >= 1 && n <= 100 && factor >= 1 && factor <= 10);
    std::function<int(int)> op = [&factor](int k) { return k * factor; };
    factor = 0;
    int y = op(n);
    assert(y == 0);
    return y;
}

// rules: SLV-174
// expect: stone: not silver: call of an empty std::function (throws std::bad_function_call)
int empty_call(int x) {
    // expect-warning: the initialisation of 'op' has no effect
    std::function<int(int)> op;
    return op(x);
}

// rules: SLV-174
// expect: stone: not silver: call of an empty std::function (throws std::bad_function_call)
int empty_in_one_branch(int x, bool flag) {
    std::function<int(int)> op = half;
    if (flag) op = nullptr;
    return op(x);
}

// rules: SLV-174
// expect: silver: assuming
int tested_first(int x, bool flag) {
    std::function<int(int)> op = half;
    if (flag) op = nullptr;
    return op ? op(x) : 0;
}

// rules: SLV-174
// expect: stone: not silver: arithmetic overflow on signed *
int overflow_in_one_branch(int x, bool flag) {
    PORK_PRE(x >= 0 && x <= 1000);
    std::function<int(int)> op = half;
    if (flag) op = [](int n) { return n * 10000000; };
    return op(x);
}

// On the branch with the lambda the argument is small enough; the last
// call holds half.
// rules: SLV-174
// expect: silver: assuming
int overflow_branch_excluded(int x, bool flag) {
    PORK_PRE(x >= 0 && x <= 1000);
    std::function<int(int)> op = half;
    if (flag) op = [](int n) { return n * 10000000; };
    if (flag) return op(x % 100);
    return op(x);
}

// rules: SLV-174
// expect: stone: not silver: precondition of 'local_function::split'
int precondition_in_one_branch(bool flag) {
    std::function<int(int)> op = half;
    if (flag) op = split;
    return op(0);
}

// rules: SLV-174
// expect: silver: assuming
int precondition_kept(bool flag) {
    std::function<int(int)> op = half;
    if (flag) op = split;
    return op(5);
}

// rules: SLV-174
// expect: silver: std::vector size <= 16
int transformed_sum(const std::vector<int>& v, int factor, bool flag) {
    PORK_PRE(v.size() <= 4 && factor >= 1 && factor <= 10);
    std::function<int(int)> op = [factor](int n) { return n % 101 * factor; };
    if (flag) op = tens;
    std::vector<int> out(v.size());
    std::transform(v.begin(), v.end(), out.begin(), op);
    int s = std::accumulate(out.begin(), out.end(), 0);
    assert(s >= -4000 && s <= 4000);
    return s;
}

// rules: SLV-174
// expect: stone: not silver: assertion 's <= 100'
int transformed_sum_wrong(const std::vector<int>& v, int factor) {
    PORK_PRE(v.size() <= 4 && factor >= 1 && factor <= 10);
    std::function<int(int)> op = [factor](int n) { return n % 101 * factor; };
    std::vector<int> out(v.size());
    std::transform(v.begin(), v.end(), out.begin(), op);
    int s = std::accumulate(out.begin(), out.end(), 0);
    assert(s <= 100);
    return s;
}

// rules: SLV-174
// expect: silver: std::vector size <= 16
int summed_digits(const std::vector<int>& v) {
    PORK_PRE(v.size() <= 4);
    int sum = 0;
    std::function<void(int)> add = [&sum](int n) { sum += n % 10; };
    std::for_each(v.begin(), v.end(), add);
    assert(sum >= -36 && sum <= 36);
    return sum;
}

// The calls write through the reference: sum is not always 0.
// rules: SLV-174
// expect: stone: not silver: assertion 'sum == 0'
int summed_digits_wrong(const std::vector<int>& v) {
    PORK_PRE(v.size() <= 4);
    int sum = 0;
    std::function<void(int)> add = [&sum](int n) { sum += n % 10; };
    std::for_each(v.begin(), v.end(), add);
    assert(sum == 0);
    return sum;
}

// std::transform has no fixed order of calls.
// rules: SLV-174
// expect: stone: not silver (not supported yet): Silver does not handle std::function 'count' with a lambda that captures by reference
int counted_in_transform(const std::vector<int>& v) {
    PORK_PRE(v.size() <= 4);
    int seen = 0;
    std::function<int(int)> count = [&seen](int n) { return n % 10 + seen; };
    std::vector<int> out(v.size());
    std::transform(v.begin(), v.end(), out.begin(), count);
    return seen;
}

}  // namespace local_function
