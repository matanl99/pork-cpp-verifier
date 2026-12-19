// pork-args: --silver
// std-trust: builtin
//
// SLV-172: std::transform and std::for_each with the name of a function or
// a local function pointer: each element goes to the target the pointer
// holds, as a direct call with its precondition checked.

#include <algorithm>
#include <cassert>
#include <vector>
#include <pork/annotations.hpp>

namespace callables_silver {

// rules: SLV-160
// expect: silver
int fifth(int v) { return v / 5; }
// rules: SLV-160
// expect: silver
int seventh(int v) { return v / 7; }
// rules: SLV-160
// expect: silver
int share(int v) {
    PORK_PRE(v != 0);
    return 70 / v;
}
// rules: SLV-160
// expect: silver
void nonnegative(int v) { PORK_PRE(v >= 0); }

// rules: SLV-172
// expect: silver: assuming
int by_name() {
    std::vector<int> v{35, 70};
    std::transform(v.begin(), v.end(), v.begin(), &seventh);
    assert(v[0] == 5 && v[1] == 10);
    return v[1];
}

// rules: SLV-172
// expect: silver: assuming
int by_pointer(bool small) {
    std::vector<int> v{35, 70};
    int (*f)(int) = fifth;
    if (small) f = seventh;
    std::transform(v.begin(), v.end(), v.begin(), f);
    assert(v[0] == (small ? 5 : 7));
    return v[1];
}

// The other target gives 7, not 5.
// rules: SLV-172
// expect: stone: not silver: assertion 'v[0] == 5'
int by_pointer_wrong(bool small) {
    std::vector<int> v{35, 70};
    int (*f)(int) = fifth;
    if (small) f = seventh;
    std::transform(v.begin(), v.end(), v.begin(), f);
    assert(v[0] == 5);
    return v[1];
}

// Only share fails, and only on the last element.
// rules: SLV-172
// expect: stone: not silver: precondition of 'callables_silver::share'
int last_element(bool shared) {
    std::vector<int> v{7, 0};
    int (*f)(int) = fifth;
    if (shared) f = share;
    std::transform(v.begin(), v.end(), v.begin(), f);
    return v[0];
}

// rules: SLV-172
// expect: silver: assuming
int no_zero(bool shared) {
    std::vector<int> v{7, 5};
    int (*f)(int) = fifth;
    if (shared) f = share;
    std::transform(v.begin(), v.end(), v.begin(), f);
    return v[0];
}

// rules: SLV-172
// expect: silver: assuming
void each_through(const std::vector<int>& v) {
    PORK_PRE(v.size() <= 2);
    PORK_PRE(v.empty() || v[0] >= 0);
    PORK_PRE(v.size() < 2 || v[1] >= 0);
    void (*f)(int) = nonnegative;
    std::for_each(v.begin(), v.end(), f);
}

// rules: SLV-172
// expect: stone: not silver: precondition of 'callables_silver::nonnegative'
void each_named() {
    std::vector<int> v{1, -2};
    std::for_each(v.begin(), v.end(), nonnegative);
}

}  // namespace callables_silver
