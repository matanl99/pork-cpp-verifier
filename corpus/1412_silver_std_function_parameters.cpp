// pork-args: --silver
// std-trust: builtin
//
// SLV-241, STN-264: a std::function parameter of a function with internal
// linkage is proved for every callable the unit's calls give it. In the
// function's own proof a lambda's captures have any valid value; a caller's
// proof passes the real ones.

#include <cassert>
#include <functional>
#include <pork/annotations.hpp>

namespace known_targets {

// rules: SLV-241, STN-264
// expect: silver: assuming dispatch std::function::operator(), std::function::function, std::function::operator bool, std::function::operator=, type std::function
static int apply(const std::function<int(int)>& f, int a) { return f(a); }

// A std::function by value, tested, and passed on to apply.
// rules: SLV-241, STN-264
// expect: silver: assuming dispatch std::function::operator(), std::function::function, std::function::operator bool, std::function::operator=, type std::function
static int apply_if_set(std::function<int(int)> g, int a) { return g ? apply(g, a) : 0; }

// rules: SLV-241, STN-264
// expect: silver
int quarter(int v) { return v / 4; }

// rules: SLV-241, STN-264
// expect: silver: assuming dispatch std::function::operator(), std::function::function, std::function::operator bool, std::function::operator=, type std::function
int low_bits(int k) {
    int base = 3;
    int r = apply([base](int x) { return (x & 0xff) + (base & 0xff); }, k);
    int s = apply([&base](int x) { return x & base; }, k);
    assert(apply([base](int x) { return (x & 0xff) + (base & 0xff); }, 1) == 4);
    std::function<int(int)> op = quarter;
    if (k > 0) op = [base](int x) { return x & base; };
    return r + s + apply(quarter, k) / 2 + apply_if_set(op, 8);
}

}  // namespace known_targets

namespace one_target_overflows {

// The capture has any value in apply's own proof.
// rules: SLV-241, STN-264
// expect: stone: not silver (error): arithmetic overflow on signed + in x + base
// expect[esbmc]: stone: not silver (error): arithmetic overflow on signed +
static int apply(const std::function<int(int)>& f, int a) { return f(a); }

// rules: SLV-241, STN-264
// expect: silver: assuming dispatch std::function::operator(), std::function::function, std::function::operator bool, std::function::operator=, type std::function
int small_sums() {
    int base = 5;
    int r = apply([base](int x) { return x + base; }, 10);
    assert(r == 15);
    return r + apply([](int x) { return x / 3; }, 9);
}

}  // namespace one_target_overflows

namespace external_linkage {

// rules: SLV-241, STN-264
// expect: stone: not silver (not supported yet): Silver does not handle std::function parameter 'f' whose targets are not known yet: a call through it dispatches (SLV-34), and 'f' is a parameter of 'apply', which another file may call with other callables: make it static or put it in an anonymous namespace
int apply(const std::function<int(int)>& f, int a) { return f(a); }

// rules: SLV-241, STN-264
// expect: stone: not silver (not supported yet): Silver does not handle std::function parameter 'f' of 'external_linkage::apply' whose targets are not known yet: a call through it dispatches (SLV-34), and 'f' is a parameter of 'apply', which another file may call with other callables: make it static or put it in an anonymous namespace
int third(int k) { return apply([](int x) { return x / 3; }, k); }

}  // namespace external_linkage

namespace given_from_outside {

// rules: SLV-241, STN-264
// expect: stone: not silver (not supported yet): Silver does not handle std::function parameter 'f' whose targets are not known yet: a call through it dispatches (SLV-34), and 'f' is given 'g', and 'g' is a parameter of 'forward', which another file may call with other callables
static int apply(const std::function<int(int)>& f, int a) { return f(a); }

// rules: SLV-241, STN-264
// expect: stone: not silver (not supported yet): Silver does not handle std::function parameter 'g' whose targets are not known yet: a call through it dispatches (SLV-34), and 'g' is a parameter of 'forward', which another file may call with other callables
int forward(const std::function<int(int)>& g, int a) { return apply(g, a); }

}  // namespace given_from_outside

namespace given_empty {

// rules: SLV-241, STN-264
// expect: stone: not silver (error): call of an empty std::function (throws std::bad_function_call)
static int apply(const std::function<int(int)>& f, int a) { return f(a); }

// rules: SLV-241, STN-264
// expect: stone: not silver (error): call of an empty std::function (throws std::bad_function_call)
int none(int k) { return apply([](int x) { return x / 2; }, k) + apply(nullptr, k); }

}  // namespace given_empty

namespace kept_in_a_local {

// rules: SLV-241, STN-264
// expect: stone: not silver (not supported yet): Silver does not handle std::function parameter 'f' whose targets are not known yet: a call through it dispatches (SLV-34), and 'f' is used other than called, tested or passed on to such a parameter
static int apply(const std::function<int(int)>& f, int a) {
    std::function<int(int)> copy = f;
    return copy(a);
}

// rules: SLV-241, STN-264
// expect: stone: not silver (not supported yet): Silver does not handle std::function parameter 'f' of 'kept_in_a_local::apply' whose targets are not known yet: a call through it dispatches (SLV-34), and 'f' is used other than called, tested or passed on to such a parameter
int halves(int k) { return apply([](int x) { return x / 2; }, k); }

}  // namespace kept_in_a_local

namespace with_contract {

// The contract version gives what a target's captures by reference name new
// values: the call may write them.
// rules: SLV-241, STN-264
// expect: silver: assuming dispatch std::function::operator(), std::function::function, std::function::operator bool, std::function::operator=, type std::function
static int last(const std::function<int(int)>& f, int n) {
    PORK_PRE(n >= 0 && n < 4);
    PORK_POST(int r, r >= 0);
    int r = 0;
    for (int i = 0; i < n; ++i) r = f(i) & 0xff;
    return r;
}

// rules: SLV-241, STN-264
// expect: stone: not silver (error): assertion 'sum == 0'
int kept() {
    int sum = 0;
    int r = last([&sum](int x) { sum = x; return x; }, 3);
    assert(sum == 0);
    return r;
}

}  // namespace with_contract
