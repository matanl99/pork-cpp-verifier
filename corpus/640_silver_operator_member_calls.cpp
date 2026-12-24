// pork-args: --silver
//
// Calls of conversion functions and operators, written or implicit, where
// pork looks for calls by name: a condition (the loan model's null tests),
// a loop bound (a size() call), an equality of std::string, an operator of
// the program. A conversion function or an operator has no simple name, and
// the checks pass over it: the verdicts are those of the code.
// std-trust: builtin

#include <cstddef>
#include <pork/annotations.hpp>
#include <span>
#include <string>
#include <vector>

namespace opcalls {

struct Flag {
    bool on;
    // rules: SLV-1
    // expect: silver
    explicit operator bool() const { return on; }
    // rules: SLV-1
    // expect: silver
    bool operator==(const Flag&) const = default;
};

struct Count {
    std::size_t n;
    // rules: SLV-1
    // expect: silver
    operator std::size_t() const { return n; }
    // rules: SLV-1
    // expect: silver
    std::size_t operator()(std::size_t k) const { return k < 1000 ? k + (n % 1000) : k; }
};

// explicit operator bool in conditions
// rules: SLV-1
// expect: silver
int pick(const Flag& f, const Flag& g) {
    if (f) return 1;
    if (f == g) return 2;
    return f ? 3 : 0;
}

// a conversion function as the bound of a loop; the bound is not known
// rules: SLV-16
// expect: stone: not silver: loop proof reached the unrolling limit of 64 steps
std::size_t count_to(const Count& c) {
    std::size_t s = 0;
    for (std::size_t i = 0; i < c; ++i) s += 1;
    return s;
}

// a call operator next to size() in the condition
// rules: SLV-1
// expect: silver: assuming std::vector
std::size_t count_both(const Count& c, const std::vector<int>& v) {
    std::size_t s = 0;
    for (std::size_t i = 0; i < v.size() && i < 8 && i < c(1); ++i) s += 1;
    return s;
}

// rules: SLV-1
// expect: silver: assuming std::operator==, std::string size <= 16
bool same(const std::string& a, const std::string& b) { return a == b && !(a != b); }

// rules: SLV-1
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
std::size_t smaller(std::span<const int> s, const Count& c) {
    return s.size() < c ? s.size() : std::size_t{c};
}

}  // namespace opcalls
