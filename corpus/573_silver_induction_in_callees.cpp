// pork-args: --silver --unwind=3
//
// SLV-125, an induction loop in a called function: its result depends on
// the round the proof jumps to, so the same predicate assumed (a
// precondition of the root) and checked (the precondition of a call) may
// disagree. When the proof fails it is made again with the called
// functions' induction loops unrolled and the root's kept. With
// --unwind=3 an unrolled loop over up to 16 elements stops at `loop may
// need more than 3 iterations`; one over an array of 8 is unrolled whole.

// std-trust: builtin
#include <array>
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>
#include <vector>

namespace callees {

// rules: SLV-17
// expect: silver
bool small_step(bool ok, std::uint8_t b) {
    PORK_POST(bool r, r == (ok && b < 200));
    return ok && b < 200;
}

// rules: SLV-125
// expect: silver: assuming
bool all_small(const std::vector<std::uint8_t>& v) {
    bool ok = true;
    for (std::uint8_t b : v) ok = small_step(ok, b);
    return ok;
}

// rules: SLV-17
// expect: silver: assuming
std::size_t needs_small(const std::vector<std::uint8_t>& v) {
    PORK_PRE(all_small(v));
    PORK_POST(std::size_t, true);
    return v.size();
}

// No loop of its own: the proof with all_small unrolled is the unrolled
// program, and its finding is the model's bound (not a false
// `precondition of 'callees::needs_small'`).
// rules: SLV-125
// expect: stone: not silver: loop may need more than 3 iterations
std::size_t check_all(const std::vector<std::uint8_t>& v) {
    PORK_PRE(all_small(v));
    return needs_small(v);
}

using Block = std::array<std::uint8_t, 8>;

// rules: SLV-125
// expect: silver: assuming
bool block_small(const Block& blk) {
    bool ok = true;
    for (std::uint8_t b : blk) ok = small_step(ok, b);
    return ok;
}

// rules: SLV-17
// expect: silver: assuming
std::uint8_t use_block(const Block& blk) {
    PORK_PRE(block_small(blk));
    PORK_POST(std::uint8_t r, r < 200);
    return blk[0];
}

// rules: SLV-17
// expect: silver
std::uint32_t mix(std::uint32_t s, std::uint8_t b) {
    PORK_POST(std::uint32_t, true);
    return (s ^ b) * 0x01000193u;
}

// The root's own induction loop over a vector (beyond --unwind=3 unrolled)
// and block_small, called twice, unrolled over its 8 elements.
// rules: SLV-125
// expect: silver: assuming
std::uint32_t mix_checked(const Block& blk, const std::vector<std::uint8_t>& data) {
    PORK_PRE(block_small(blk));
    std::uint32_t s = 0x811C9DC5u;
    for (std::uint8_t b : data) s = mix(s, b);
    return s ^ use_block(blk);
}

}  // namespace callees
