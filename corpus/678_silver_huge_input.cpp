// pork-args: --silver --silver-jobs=1
//
// SLV-59 for inputs of at least 64 KiB: cbmc proves such a program with
// arrays as uninterpreted functions and its built-in solver, and an
// arbitrary new value for the array (after a contract, at the jump of an
// induction loop) is assigned in place. A step over a 256 KiB array and the
// loops over it are proved in seconds.

// std-trust: builtin
#include <array>
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>

namespace huge_input {

using Bytes = std::array<std::uint8_t, 262144>;

struct Sum {
    std::uint64_t total;
};

// rules: SLV-59
// expect: silver: assuming std::array
void invert_at(Bytes& a, std::size_t k) {
    PORK_PRE(k < a.size());
    PORK_POST(void, true);
    a[k] = static_cast<std::uint8_t>(255 - a[k]);
}

// rules: SLV-59
// expect: silver: assuming std::array
bool add_at(const Bytes& a, std::size_t k, Sum& s) {
    PORK_PRE(k < a.size() && s.total <= (k << 8));
    PORK_POST(bool, s.total <= ((k + 1) << 8));
    s.total += a[k];
    return true;
}

// rules: SLV-59, SLV-125
// expect: silver: assuming std::array
void invert(Bytes& a) {
    PORK_POST(void, true);
    for (std::size_t k = 0; k < a.size(); ++k) invert_at(a, k);
}

// rules: SLV-59, SLV-125
// expect: silver: assuming std::array
std::uint64_t total(const Bytes& a) {
    PORK_POST(std::uint64_t r, r <= (std::uint64_t{a.size()} << 8));
    Sum s{0};
    for (std::size_t k = 0; k < a.size(); ++k)
        if (!add_at(a, k, s)) break;
    return s.total;
}

// An error is still found: the last element is past the end.
// rules: SLV-59
// expect: stone: not silver (error): precondition of 'std::array::operator[]'
std::uint8_t past_end(const Bytes& a, std::size_t k) {
    PORK_PRE(k <= a.size());
    return a[k];
}

}  // namespace huge_input
