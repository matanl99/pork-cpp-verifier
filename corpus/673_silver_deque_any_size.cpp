// pork-args: --silver
//
// SLV-130 for std::deque: a deque of integers that the function uses in
// place (index, size, empty, front, back, passed by reference) has model B
// as a std::vector does, and is proved for every size, also in induction
// loops (SLV-125). Push and pop, which move elements, keep model A's bound.

// std-trust: builtin
#include <cstddef>
#include <cstdint>
#include <deque>
#include <pork/annotations.hpp>

namespace deque_any {

constexpr std::size_t kMax = std::size_t{1} << 24;

struct Total {
    std::uint64_t sum;
};

// rules: SLV-130
// expect: silver: assuming std::deque size <= PTRDIFF_MAX / element size
bool add_at(const std::deque<std::uint16_t>& d, std::size_t k, Total& t) {
    PORK_PRE(k < d.size() && k < kMax && t.sum <= (k << 16));
    PORK_POST(bool, t.sum <= ((k + 1) << 16));
    t.sum += d[k];
    return true;
}

// rules: SLV-125, SLV-130
// expect: silver: assuming std::deque size <= PTRDIFF_MAX / element size
std::uint64_t total(const std::deque<std::uint16_t>& d) {
    PORK_PRE(d.size() <= kMax);
    Total t{0};
    for (std::size_t k = 0; k < d.size(); ++k)
        if (!add_at(d, k, t)) break;
    return t.sum;
}

// rules: SLV-130
// expect: silver: assuming std::deque size <= PTRDIFF_MAX / element size
void halve_at(std::deque<std::uint16_t>& d, std::size_t k) {
    PORK_PRE(k < d.size());
    PORK_UNCHANGED(d.size());
    PORK_POST(void, true);
    d[k] = static_cast<std::uint16_t>(d[k] / 2u);
}

// Written in place.
// rules: SLV-125, SLV-130
// expect: silver: assuming std::deque size <= PTRDIFF_MAX / element size
void halve(std::deque<std::uint16_t>& d) {
    for (std::size_t k = 0; k < d.size(); ++k) halve_at(d, k);
}

// rules: SLV-130
// expect: silver: assuming std::deque size <= PTRDIFF_MAX / element size
std::uint16_t ends(const std::deque<std::uint16_t>& d) {
    if (d.empty()) return 0;
    return static_cast<std::uint16_t>(d.front() ^ d.back());
}

// Wrong for more than 1000 elements: found only in model B, where the
// reason ends with "(with a std::deque of any size)".
// rules: SLV-130
// expect: stone: not silver (error): precondition of 'std::deque::operator[]'
std::uint16_t far(const std::deque<std::uint16_t>& d) {
    if (d.size() > 1000) return d[2 * d.size()];
    return 0;
}

// Moves the elements: model A only.
// rules: SLV-130
// expect: silver: assuming std::deque size <= 16,
void rotate(std::deque<std::uint16_t>& d) {
    if (d.empty()) return;
    std::uint16_t x = d.back();
    d.pop_back();
    d.push_front(x);
}

}  // namespace deque_any
