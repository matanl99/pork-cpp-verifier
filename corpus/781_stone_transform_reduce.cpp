// STN-77, STN-189: std::transform_reduce over one range (first, last,
// init, binary_op, unary_op) reads [first, last). The two iterators shall
// come from one object, and the operations shall not change the elements.
// std-trust: builtin

#include <array>
#include <functional>
#include <numeric>
#include <vector>

namespace one_range {

// rules: STN-77
// expect: stone: assuming
long squares(const std::vector<long>& v) {
    return std::transform_reduce(v.begin(), v.end(), 0L, std::plus<long>{}, [](long e) { return e * e; });
}

// rules: STN-77
// expect: stone: assuming
int doubled(std::array<int, 3> a) {
    return std::transform_reduce(a.begin(), a.end(), 1, std::plus<int>{}, [](int e) { return 2 * e; });
}

// rules: STN-77
// expect: not-stone: loans: the range (first, last) of 'std::transform_reduce' is 'p[*]' to 'q[*]', which are not known to be the same object
int across(std::vector<int> p, std::vector<int> q) {
    return std::transform_reduce(p.begin(), q.end(), 0, std::plus<int>{}, [](int e) { return e; });
}

// rules: STN-189
// expect: not-stone: calls std::transform_reduce with 'lambda at line 35' (takes 'e' as a non-const reference), which may change the elements it is given
int resets(std::vector<int> p) {
    return std::transform_reduce(p.begin(), p.end(), 0, std::plus<int>{},
                                 [](int& e) {
                                     e = 0;
                                     return e;
                                 });
}

// The form with two ranges has other positions and no roles yet.
// rules: STN-77
// expect: not-stone: loans: the iterator arguments of 'std::transform_reduce' have no roles in summaries/std.txt
int paired(std::vector<int> p, std::vector<int> q) {
    return std::transform_reduce(p.begin(), p.end(), q.begin(), 0);
}

}  // namespace one_range
