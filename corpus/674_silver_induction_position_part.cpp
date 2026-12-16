// pork-args: --silver
//
// SLV-125 with a part at a position from the state: besides k's part of
// data, the step may get `s.subspan(e).first<M>()` of another std::span
// parameter s, with e an expression without side effects (`w.pos`). The
// part is checked against s's size at the first round, and after every
// round for the next one, from the step's postcondition. A span used only
// that way and through size() has any size. Output that moves by a varying
// amount (escaping) and input read at such a position (decoding) are then
// proved for every size.

// std-trust: builtin
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>
#include <span>

namespace position_part {

constexpr std::size_t kMax = std::size_t{1} << 20;
constexpr std::uint8_t kEscape = 0x1B;

struct Writer {
    std::size_t pos;
};

// One byte in, one or two out.
// rules: SLV-17
// expect: silver: assuming type std::span
bool escape_at(std::size_t k, std::span<const std::uint8_t, 1> in, std::span<std::uint8_t, 2> out, Writer& w) {
    PORK_PRE(k <= kMax && w.pos <= 2 * k);
    PORK_POST(bool, w.pos <= 2 * (k + 1));
    out[0] = in[0];
    if (in[0] == kEscape) {
        out[1] = kEscape;
        w.pos += 2;
    } else {
        w.pos += 1;
    }
    return true;
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
std::size_t escape(std::span<const std::uint8_t> in, std::span<std::uint8_t> out) {
    PORK_PRE(in.size() <= kMax && out.size() >= 2 * in.size());
    Writer w{0};
    for (std::size_t k = 0; k + 1 <= in.size(); ++k)
        if (!escape_at(k, in.subspan(k).first<1>(), out.subspan(w.pos).first<2>(), w)) break;
    return w.pos;
}

// Wrong: the output may be too short for escaped bytes.
// rules: SLV-125
// expect: stone: not silver (error)
std::size_t escape_short(std::span<const std::uint8_t> in, std::span<std::uint8_t> out) {
    PORK_PRE(in.size() <= kMax && out.size() >= in.size());
    Writer w{0};
    for (std::size_t k = 0; k + 1 <= in.size(); ++k)
        if (!escape_at(k, in.subspan(k).first<1>(), out.subspan(w.pos).first<2>(), w)) break;
    return w.pos;
}

struct Reader {
    std::size_t pos;
};

// Two bytes in (a little-endian pair), one 16-bit value out.
// rules: SLV-17
// expect: silver: assuming type std::span
bool pair_at(std::size_t k, std::span<const std::uint8_t, 2> in, std::span<std::uint16_t, 1> out, Reader& r) {
    PORK_PRE(k <= kMax && r.pos == 2 * k);
    PORK_POST(bool, r.pos == 2 * (k + 1));
    out[0] = static_cast<std::uint16_t>(in[0] | (in[1] << 8));
    r.pos += 2;
    return true;
}

// The input read at the reader's position, the output by k.
// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
void decode(std::span<const std::uint8_t> in, std::span<std::uint16_t> out) {
    PORK_PRE(out.size() <= kMax && in.size() >= 2 * out.size());
    Reader r{0};
    for (std::size_t k = 0; k + 1 <= out.size(); ++k)
        if (!pair_at(k, in.subspan(r.pos).first<2>(), out.subspan(k).first<1>(), r)) break;
}

}  // namespace position_part
