// pork-args: --silver --unwind=3
//
// SLV-125 with SLV-130: a loop that writes the output a part at a time while
// the step reads the input at a position it computes (a mirror, a rotation, a
// lookup) is proved for every size of both when the output is a span given to
// the step as parts and the input a std::vector taken by reference and used in
// place. The loop is proved by induction (here with --unwind=3, so an
// unrolled loop would stop at the bound), the step in model B. The same step
// with the input as a std::span<const T> of integers used in place is proved
// for every size too: such a span has model B as well (SLV-130).

// std-trust: builtin
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>
#include <span>
#include <vector>

namespace randomread {

using Byte = std::uint8_t;
constexpr std::size_t kSide = 4096;

struct Grid {
    std::size_t width;
    std::size_t height;
};

// Byte k of a grid mirrored left to right: the byte at the same row and the
// mirrored column of src. Returns false when src is too short.
// rules: SLV-130
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
bool mirror_byte(std::size_t k, const std::vector<Byte>& src, std::span<Byte, 1> out, Grid g) {
    PORK_PRE(g.width > 0 && g.width <= kSide && g.height <= kSide);
    PORK_POST(bool, true);
    std::size_t row = k / g.width;
    std::size_t col = k % g.width;
    if (row >= g.height) return false;
    std::size_t from = row * g.width + (g.width - 1 - col);
    if (from >= src.size()) return false;
    out[0] = src[from];
    return true;
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size, std::vector size <= PTRDIFF_MAX / element size
bool mirror(const std::vector<Byte>& src, std::span<Byte> dst, Grid g) {
    PORK_PRE(g.width > 0 && g.width <= kSide && g.height <= kSide);
    for (std::size_t k = 0; k + 1 <= dst.size(); k += 1)
        if (!mirror_byte(k, src, dst.subspan(k).first<1>(), g)) return false;
    return true;
}

// The input as a span of integers, read anywhere in place: model B, any size.
// rules: SLV-128, SLV-130
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
bool mirror_byte_span(std::size_t k, std::span<const Byte> src, std::span<Byte, 1> out, Grid g) {
    PORK_PRE(g.width > 0 && g.width <= kSide && g.height <= kSide);
    PORK_POST(bool, true);
    std::size_t row = k / g.width;
    std::size_t col = k % g.width;
    if (row >= g.height) return false;
    std::size_t from = row * g.width + (g.width - 1 - col);
    if (from >= src.size()) return false;
    out[0] = src[from];
    return true;
}

// The loop is proved by induction, the step for any size.
// rules: SLV-125, SLV-128, SLV-130
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
bool mirror_span(std::span<const Byte> src, std::span<Byte> dst, Grid g) {
    PORK_PRE(g.width > 0 && g.width <= kSide && g.height <= kSide);
    for (std::size_t k = 0; k + 1 <= dst.size(); k += 1)
        if (!mirror_byte_span(k, src, dst.subspan(k).first<1>(), g)) return false;
    return true;
}

// The check of the computed position is what the proof needs: without it the
// read can fall outside src for some size.
// rules: SLV-13
// expect: stone: not silver: precondition of 'std::vector::operator[]': index < size()
bool mirror_byte_unchecked(std::size_t k, const std::vector<Byte>& src, std::span<Byte, 1> out, Grid g) {
    PORK_PRE(g.width > 0 && g.width <= kSide && g.height <= kSide);
    PORK_POST(bool, true);
    std::size_t row = k / g.width;
    std::size_t col = k % g.width;
    if (row >= g.height) return false;
    out[0] = src[row * g.width + (g.width - 1 - col)];
    return true;
}

}  // namespace randomread

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"randomread::mirror", [] {
       std::vector<randomread::Byte> src{1, 2, 3, 4, 5, 6};
       std::vector<randomread::Byte> dst(6, 0);
       bool ok = randomread::mirror(src, dst, randomread::Grid{3, 2});
       return ok && dst == std::vector<randomread::Byte>{3, 2, 1, 6, 5, 4} ? 0 : 1;
     }},
    {"randomread::mirror_span", [] {
       std::vector<randomread::Byte> src{1, 2, 3, 4, 5, 6};
       std::vector<randomread::Byte> dst(6, 0);
       bool ok = randomread::mirror_span(src, dst, randomread::Grid{3, 2});
       return ok && dst == std::vector<randomread::Byte>{3, 2, 1, 6, 5, 4} ? 0 : 1;
     }},
    {"randomread::mirror#short", [] {
       std::vector<randomread::Byte> src{1, 2, 3};
       std::vector<randomread::Byte> dst(6, 0);
       return randomread::mirror(src, dst, randomread::Grid{3, 2}) ? 1 : 0;
     }})
#endif
