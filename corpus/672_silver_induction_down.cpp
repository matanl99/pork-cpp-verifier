// pork-args: --silver
//
// SLV-125 down: `for (std::size_t k = E; k-- > 0;)` and
// `std::size_t k = E; while (k-- > 0)` run their rounds with k = E - 1 down
// to 0 and are proved by induction, as a loop up. E is read once. The
// arrays have 4096 elements, far more rounds than --unwind.

// std-trust: builtin
#include <array>
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>

namespace down {

constexpr std::size_t kSize = 4096;
using Plane = std::array<std::uint8_t, kSize>;

// rules: SLV-17
// expect: silver: assuming std::array
void invert_at(Plane& p, std::size_t k) {
    PORK_PRE(k < p.size());
    PORK_POST(void, true);
    p[k] = static_cast<std::uint8_t>(255 - p[k]);
}

// rules: SLV-125
// expect: silver: assuming std::array
void invert_back(Plane& p) {
    for (std::size_t k = p.size(); k-- > 0;) invert_at(p, k);
}

// After the loop k has wrapped around, as in C++.
// rules: SLV-125
// expect: silver: assuming std::array
std::size_t invert_back_while(Plane& p) {
    std::size_t k = kSize;
    while (k-- > 0) invert_at(p, k);
    return k;
}

struct Total {
    std::uint64_t sum;
};

// rules: SLV-17
// expect: silver: assuming std::array
bool add_at(const Plane& p, std::size_t k, Total& t) {
    PORK_PRE(k < p.size() && t.sum <= ((kSize - 1 - k) << 8));
    PORK_POST(bool, t.sum <= ((kSize - k) << 8));
    t.sum += p[k];
    return true;
}

// A running total from the end.
// rules: SLV-125
// expect: silver: assuming std::array
std::uint64_t total_back(const Plane& p) {
    Total t{0};
    for (std::size_t k = kSize; k-- != 0;)
        if (!add_at(p, k, t)) break;
    return t.sum;
}

// Wrong: the first round has k = kSize.
// rules: SLV-125
// expect: stone: not silver (error): precondition of 'down::invert_at'
void invert_one_too_many(Plane& p) {
    for (std::size_t k = kSize + 1; k-- > 0;) invert_at(p, k);
}

// rules: SLV-17
// expect: silver: assuming std::array
bool first_only(const Plane& p, std::size_t k, Total& t) {
    PORK_PRE(k < p.size() && t.sum == 0);
    PORK_POST(bool, true);
    t.sum += p[k];
    return true;
}

// Wrong: the step's postcondition does not give its precondition back.
// rules: SLV-125
// expect: stone: not silver (error): precondition of 'down::first_only'
std::uint64_t total_first_only(const Plane& p) {
    Total t{0};
    for (std::size_t k = kSize; k-- > 0;)
        if (!first_only(p, k, t)) break;
    return t.sum;
}

}  // namespace down
