// pork-args: --silver --unwind=3
//
// SLV-125: a round may write the std::array of the loop's condition
// (pass it to a T& parameter of step) with no contract on its size: the
// size is in the type and cannot change. Before, such a loop was unrolled:
// a 4096-byte block timed out and a 65536-byte block crashed the solver.
//
// With --unwind=3, a loop that is unrolled is the finding `loop proof reached
// the unrolling limit of 3 steps`; a loop proved by induction needs no rounds.
// Where a round starts by a jump, the array is havocked, so a round cannot
// rely on what earlier rounds left in it.

// std-trust: builtin
#include <array>
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>

namespace block {

using Block = std::array<std::uint8_t, 65536>;
using Small = std::array<std::uint8_t, 4>;

// rules: SLV-17
// expect: silver: assuming
void flip_at(Block& b, std::size_t k) {
    PORK_PRE(k < b.size());
    PORK_POST(void, true);
    b[k] = static_cast<std::uint8_t>(255 - b[k]);
}

// rules: SLV-125
// expect: silver: assuming
void flip_all(Block& b) {
    for (std::size_t k = 0; k < b.size(); ++k) flip_at(b, k);
}

// The bool form with a while loop and the counter living on.
// rules: SLV-17
// expect: silver: assuming
bool clear_at(std::size_t k, Block& b) {
    PORK_PRE(k < b.size());
    PORK_POST(bool, true);
    b[k] = 0;
    return true;
}

// rules: SLV-125
// expect: silver: assuming
std::size_t clear_all(Block& b) {
    std::size_t k = 0;
    while (k < b.size()) {
        if (!clear_at(k, b)) break;
        ++k;
    }
    return k;
}

// A local array, then the array read after the loop: the loop wrote it, so
// it is not known to be all zero any more. b[0] - 255 is 0 after the flips.
// rules: SLV-17
// expect: silver: assuming
void flip_small_at(Small& b, std::size_t k) {
    PORK_PRE(k < b.size());
    PORK_POST(void, true);
    b[k] = static_cast<std::uint8_t>(255 - b[k]);
}

// rules: SLV-125
// expect: stone: not silver: division by zero
// expect[esbmc]: stone: not silver: arithmetic overflow on signed /
int after_flips(int n) {
    Small b{};
    for (std::size_t k = 0; k < b.size(); ++k) flip_small_at(b, k);
    return n / (b[0] - 255);
}

// The precondition reads an element an earlier round wrote: true at k = 0,
// false from k = 1. Starting a round from any k with any contents finds it.
// rules: SLV-17
// expect: silver: assuming
void mark_from_zero(Small& b, std::size_t k) {
    PORK_PRE(k < b.size() && b[0] == 0);
    PORK_POST(void, true);
    b[k] = 1;
}

// rules: SLV-125
// expect: stone: not silver: precondition of 'block::mark_from_zero'
void mark_all(Small& b) {
    b[0] = 0;
    for (std::size_t k = 0; k < b.size(); ++k) mark_from_zero(b, k);
}

// One past the end: the step needs k + 1 < size(), the loop gives k < size().
// rules: SLV-17
// expect: silver: assuming
void copy_next(Small& b, std::size_t k) {
    PORK_PRE(k < b.size() && k + 1 < b.size());
    PORK_POST(void, true);
    b[k + 1] = b[k];
}

// rules: SLV-125
// expect: stone: not silver: precondition of 'block::copy_next'
void smear(Small& b) {
    for (std::size_t k = 0; k < b.size(); ++k) copy_next(b, k);
}

}  // namespace block
