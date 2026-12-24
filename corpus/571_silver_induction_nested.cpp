// pork-args: --silver --unwind=3
//
// SLV-125, nested loops: a step may itself have an induction loop (its
// proof is its own, the caller uses its contract), an induction loop may
// sit inside a loop that is unrolled, and an element of a range-for may be
// passed to step as a span (an array element viewed as a span). With
// --unwind=3 an unrolled loop over up to 16 elements stops at `loop proof reached
// the unrolling limit of 3 steps`.

// std-trust: builtin
#include <array>
#include <cstdint>
#include <pork/annotations.hpp>
#include <span>
#include <vector>

namespace nested {

// rules: SLV-17
// expect: silver
std::uint32_t blend(std::uint32_t mark, std::uint8_t tone) {
    PORK_POST(std::uint32_t, true);
    return (mark ^ tone) * 0x01000193u;
}

// A step with an induction loop of its own.
// rules: SLV-125
// expect: silver: assuming
std::uint32_t blend_strip(std::uint32_t mark, std::span<const std::uint8_t> strip) {
    PORK_POST(std::uint32_t, true);
    for (std::uint8_t tone : strip) mark = blend(mark, tone);
    return mark;
}

using Strip = std::array<std::uint8_t, 8>;

// Each element (an array) goes to the step as a span.
// rules: SLV-125
// expect: silver: assuming
std::uint32_t blend_panel(const std::vector<Strip>& panel) {
    std::uint32_t mark = 0x811C9DC5u;
    for (const Strip& strip : panel) mark = blend_strip(mark, strip);
    return mark;
}

// An induction loop inside a loop of at most two rounds, which is unrolled.
// rules: SLV-125
// expect: silver: assuming
std::uint32_t blend_twice(const std::vector<std::uint8_t>& tones, int passes) {
    PORK_PRE(passes >= 0 && passes <= 2);
    std::uint32_t mark = 0x811C9DC5u;
    for (int pass = 0; pass < passes; ++pass) {
        for (std::uint8_t tone : tones) mark = blend(mark, tone);
        mark += 1u;
    }
    return mark;
}

}  // namespace nested
