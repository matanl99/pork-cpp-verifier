// pork-args: --silver
//
// SLV-120: a part of an owned array larger than the model, as a std::span
// (subspan, first, last on `std::span<const T>(a)`), is a span like any
// other: its size is checked to be at most --vector-bound. A function over
// a part of at most 16 elements is proved once, and a caller walks the whole
// array part by part.

// std-trust: builtin
#include <array>
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>
#include <span>

namespace parts {

using Block = std::array<std::uint8_t, 256>;
using Odd = std::array<std::uint8_t, 250>;

// rules: SLV-67
// expect: silver: assuming
int sum16(std::span<const std::uint8_t, 16> c) {
    PORK_POST(int r, r >= 0 && r <= 16 * 255);
    int s = 0;
    for (std::uint8_t b : c) {
        s += b;
    }
    return s;
}

// rules: SLV-17, SLV-189
// expect: silver: assuming type std::span
int sum_upto16(std::span<const std::uint8_t> c) {
    PORK_PRE(c.size() <= 16);
    PORK_POST(int r, r >= 0 && r <= 16 * 255);
    int s = 0;
    for (std::uint8_t b : c) {
        s += b;
    }
    return s;
}

// rules: SLV-120
// expect: silver: assuming
int sum_fixed_parts(const Block& a) {
    int s = 0;
    for (std::size_t k = 0; k < a.size(); k += 16) {
        s += sum16(std::span<const std::uint8_t>(a).subspan(k).first<16>());
    }
    return s;
}

// rules: SLV-120
// expect: silver: assuming
int sum_subspans(const Block& a) {
    int s = 0;
    for (std::size_t k = 0; k < a.size(); k += 16) {
        s += sum_upto16(std::span<const std::uint8_t>(a).subspan(k, 16));
    }
    return s;
}

// The last part has 10 elements.
// rules: SLV-120
// expect: silver: assuming
int sum_with_tail(const Odd& a) {
    int s = 0;
    for (std::size_t k = 0; k < a.size(); k += 16) {
        const std::size_t n = a.size() - k < 16 ? a.size() - k : 16;
        s += sum_upto16(std::span<const std::uint8_t>(a).subspan(k, n));
    }
    return s;
}

// rules: SLV-120
// expect: silver: assuming
int last_part(const Block& a) {
    return sum_upto16(std::span<const std::uint8_t>(a).last(8));
}

// Parts of 20: more than the model's span.
// rules: SLV-120
// expect: stone: not silver: a part of an array as a std::span has at most --vector-bound elements at 560_silver_array_parts.cpp:89
// expect[esbmc]: stone: not silver: precondition of 'std::span::subspan'
int too_long_parts(const Block& a) {
    int s = 0;
    for (std::size_t k = 0; k < a.size(); k += 16) {
        s += static_cast<int>(std::span<const std::uint8_t>(a).subspan(k, 20).front());
    }
    return s;
}

// One round too many: subspan(256, 16).
// rules: SLV-120
// expect: stone: not silver: precondition of 'std::span::subspan': offset <= size() && count <= size() - offset at 560_silver_array_parts.cpp:100
int one_too_many(const Block& a) {
    int s = 0;
    for (std::size_t k = 0; k <= a.size(); k += 16) {
        s += sum_upto16(std::span<const std::uint8_t>(a).subspan(k, 16));
    }
    return s;
}

// The whole array as a span is still declined (SLV-68).
// rules: SLV-68, SLV-120
// expect: stone: not silver: cannot translate to C: std::span from an array of 256 elements above --vector-bound + --vector-growth
int whole(const Block& a) {
    return sum_upto16(std::span<const std::uint8_t>(a));
}

}  // namespace parts
