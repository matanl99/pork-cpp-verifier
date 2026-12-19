// A local iterator that is only read, and that points into a standard
// container that is a known place, has a flow (BRZ-13): where std::find
// stopped depends on the value searched for and on the container, and a
// read through the iterator reads the container as it is then.

// std-trust: builtin
#include <algorithm>
#include <map>
#include <pork/annotations.hpp>
#include <span>
#include <string>
#include <vector>

namespace localiter {

struct Pair {
    std::vector<int> items;
    int wanted;
    int other;
};

// rules: BRZ-13
// expect: bronze: assuming
int found(const Pair& p) {
    PORK_DEPENDS_RESULT(p.items, p.wanted);
    const auto it = std::find(p.items.begin(), p.items.end(), p.wanted);
    return it == p.items.end() ? -1 : static_cast<int>(it - p.items.begin());
}

// The position depends on what was searched for.
// rules: BRZ-13, BRZ-6
// expect: stone: not bronze: the result depends on p.other, which PORK_DEPENDS does not allow
// expect-violation
int found_by_other(const Pair& p) {
    PORK_DEPENDS_RESULT(p.items, p.wanted);
    const auto it = std::find(p.items.begin(), p.items.end(), p.other);
    return it == p.items.end() ? 0 : 1;
}

// rules: BRZ-13
// expect: bronze: assuming
int ranges_found(const Pair& p) {
    PORK_DEPENDS_RESULT(p.items, p.wanted);
    const auto it = std::ranges::find(p.items, p.wanted);
    return it != p.items.end() ? *it : 0;
}

// A local container of constants: only the value searched for counts.
// rules: BRZ-13
// expect: bronze: assuming
int digit_index(int d) {
    PORK_DEPENDS_RESULT(d);
    const std::string digits("0123456789");
    const auto it = std::find(digits.begin(), digits.end(), static_cast<char>('0' + d));
    return static_cast<int>(it - digits.begin());
}

// A read through the iterator reads the elements as they are then.
// rules: BRZ-13, BRZ-6
// expect: stone: not bronze: the result depends on b, which PORK_DEPENDS does not allow
// expect-violation
int read_after_change(int a, int b) {
    PORK_DEPENDS_RESULT(a);
    std::vector<int> v{a, a};
    const auto it = v.cbegin();
    v[0] = b;
    return *it;
}

// rules: BRZ-13
// expect: bronze: assuming
int map_end(const std::map<int, int>& m, int k) {
    PORK_DEPENDS_RESULT(m, k);
    const auto it = m.find(k);
    return it == m.end() ? 0 : 1;
}

// A stepped iterator keeps BRZ-3.
// rules: BRZ-13, BRZ-3
// expect: stone: not bronze: flow not computed
// expect-violation
int stepped(const std::vector<int>& v) {
    PORK_DEPENDS_RESULT(v);
    auto it = v.begin();
    if (it != v.end()) ++it;
    return it == v.end() ? 0 : 1;
}

// An iterator into a view: its elements are elsewhere.
// rules: BRZ-13, BRZ-3
// expect: stone: not bronze: flow not computed
// expect-violation
int into_span(std::span<const int> s) {
    PORK_DEPENDS_RESULT(s);
    const auto it = std::find(s.begin(), s.end(), 3);
    return it == s.end() ? 0 : 1;
}

}  // namespace localiter
