// pork-args: --silver
//
// SLV-128: when two parameters of one type have different size
// assumptions, each names its parameters. Here the output is given to the
// step in parts (any size, SLV-125) and the input, a span of bool, which
// has no model B (SLV-130), is read whole (at most --vector-bound
// elements), so the verdict says which bound is on which.
// Parameters with the same assumption are not named.

// std-trust: builtin
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>
#include <span>

namespace namedbounds {

using Byte = std::uint8_t;

// rules: SLV-128
// expect: silver: assuming std::span size <= 16
bool copy_byte(std::size_t k, std::span<const bool> src, std::span<Byte, 1> out) {
    PORK_PRE(true);
    PORK_POST(bool, true);
    if (k >= src.size()) return false;
    out[0] = src[src.size() - 1 - k] ? 1 : 0;
    return true;
}

// rules: SLV-125, SLV-128
// expect: silver: assuming std::span size <= 16 for 'src', std::span size <= PTRDIFF_MAX / element size for 'dst'
bool reverse_into(std::span<const bool> src, std::span<Byte> dst) {
    for (std::size_t k = 0; k + 1 <= dst.size(); k += 1)
        if (!copy_byte(k, src, dst.subspan(k).first<1>())) return false;
    return true;
}

// Two spans with the same bound: no names.
// rules: SLV-128
// expect: silver: assuming std::span size <= 16, type std::span
bool same_first(std::span<const bool> a, std::span<const bool> b) {
    return !a.empty() && !b.empty() && a[0] == b[0];
}

// Three, two of them with the same bound.
// rules: SLV-125, SLV-128
// expect: silver: assuming std::span size <= 16 for 'src' and 'key', std::span size <= PTRDIFF_MAX / element size for 'dst'
bool reverse_keyed(std::span<const bool> src, std::span<const bool> key, std::span<Byte> dst) {
    if (key.empty() || !key[0]) return false;
    for (std::size_t k = 0; k + 1 <= dst.size(); k += 1)
        if (!copy_byte(k, src, dst.subspan(k).first<1>())) return false;
    return true;
}

}  // namespace namedbounds
