// pork-args: --silver
// std-trust: builtin
//
// SLV-171: std::transform_reduce over one range with std::plus. The terms
// may be grouped in any order ([numerics.defns], GENERALIZED_SUM), so the
// sum of the positive terms and the sum of the negative ones shall not
// overflow, even where adding from the left would not.

#include <algorithm>
#include <array>
#include <cassert>
#include <functional>
#include <numeric>
#include <vector>
#include <pork/annotations.hpp>

namespace generalized_sum {

// Each term is 0..36 and init is 1: the sum is 1..145 in any grouping.
// rules: SLV-171
// expect: silver: assuming
int bounded(std::array<int, 4> q) {
    int s = std::transform_reduce(q.begin(), q.end(), 1, std::plus<int>{}, [](int e) {
        int b = std::clamp(e, -6, 6);
        return b * b;
    });
    assert(s >= 1 && s <= 145);
    return s;
}

// rules: SLV-171
// expect: silver: assuming
long bounded_vector(const std::vector<long>& q) {
    PORK_PRE(q.size() <= 3);
    return std::transform_reduce(q.begin(), q.end(), 0L, std::plus<>{}, [](long e) { return std::clamp(e, -9L, 9L); });
}

// Four sixes give 145: the bound 144 does not hold.
// rules: SLV-171
// expect: stone: not silver: assertion 's >= 1 && s <= 144'
int bounded_too_tight(std::array<int, 4> q) {
    int s = std::transform_reduce(q.begin(), q.end(), 1, std::plus<int>{}, [](int e) {
        int b = std::clamp(e, -6, 6);
        return b * b;
    });
    assert(s >= 1 && s <= 144);
    return s;
}

// From the left, -1 + top + 1 does not overflow; top + 1 first does, and
// the standard allows that grouping.
// rules: SLV-171
// expect: stone: not silver: arithmetic overflow in 'std::transform_reduce'
int regrouped(int top) {
    PORK_PRE(top >= 2147483646);
    std::array<int, 2> q{top, 1};
    return std::transform_reduce(q.begin(), q.end(), -1, std::plus<int>{}, [](int e) { return e; });
}

// rules: SLV-171
// expect: stone: not silver: cannot translate to C: std::transform_reduce with an operation other than std::plus
int product(std::array<int, 3> q) {
    return std::transform_reduce(q.begin(), q.end(), 1, std::multiplies<int>{}, [](int e) { return e % 3; });
}

}  // namespace generalized_sum
