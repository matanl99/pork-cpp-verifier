// pork-args: --silver --unwind=3
//
// SLV-125, rounds that write: the step takes the state by T& (a table, an
// output vector, a bit position), the condition may be k < data.size() with
// a shorter last chunk, and the round may leave the loop (`if (!step(...))
// return false;` or break). Each round runs through the step's contract;
// after the loop the state is the one of the last round.
//
// With --unwind=3 and chunks of 4, a loop over up to 16 elements would need
// 4 rounds unrolled: an unrolled loop is the finding `loop proof reached the unrolling limit of
// 3 steps`, a loop proved by induction needs no rounds. (The loops
// inside the steps have a fixed count, SLV-81.)

// std-trust: builtin
#include <array>
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>
#include <vector>

namespace phase2 {


constexpr std::size_t chunk = 4;
using Histogram = std::array<std::uint32_t, 256>;

// Histogram input[start, start + chunk) into seen; a count stays below the
// number of bytes seen.
// rules: SLV-17
// expect: silver: assuming
void tally_chunk(const std::vector<std::uint8_t>& input, std::size_t start, Histogram& seen) {
    PORK_PRE(start <= input.size());
    PORK_POST(void, true);
    for (std::size_t k = 0; k < chunk; ++k) {
        if (k >= input.size() - start) return;
        std::uint8_t b = input[start + k];
        if (seen[b] < 0xFFFFFFFFu) seen[b] += 1;
    }
}

// rules: SLV-125
// expect: silver: assuming
Histogram tally_all(const std::vector<std::uint8_t>& input) {
    Histogram seen{};
    for (std::size_t start = 0; start < input.size(); start += chunk) tally_chunk(input, start, seen);
    return seen;
}

// Writes input[start, start + chunk) shifted by one into output (same size).
// rules: SLV-17
// expect: silver: assuming
bool bump_chunk(const std::vector<std::uint8_t>& input, std::size_t start, std::vector<std::uint8_t>& output) {
    PORK_PRE(start <= input.size() && output.size() == input.size());
    PORK_POST(bool, output.size() == input.size());
    for (std::size_t k = 0; k < chunk; ++k) {
        if (k >= input.size() - start) return true;
        if (input[start + k] == 0xFF) return false;
        output[start + k] = static_cast<std::uint8_t>(input[start + k] + 1);
    }
    return true;
}

// rules: SLV-125
// expect: silver: assuming
bool bump_all(const std::vector<std::uint8_t>& input, std::vector<std::uint8_t>& output) {
    PORK_PRE(output.size() == input.size());
    for (std::size_t start = 0; start < input.size(); start += chunk) {
        if (!bump_chunk(input, start, output)) return false;
    }
    return true;
}

// After the loop output keeps its size (the last round's postcondition), so
// reading output[0] when input is not empty is in range.
// rules: SLV-125
// expect: silver: assuming
int bump_then_head(const std::vector<std::uint8_t>& input, std::vector<std::uint8_t>& output) {
    PORK_PRE(output.size() == input.size());
    for (std::size_t start = 0; start < input.size(); start += chunk) {
        if (!bump_chunk(input, start, output)) return -1;
    }
    return input.empty() ? 0 : output[0];
}

// A weak postcondition: output's size is not kept, the next precondition fails.
// rules: SLV-17
// expect: silver: assuming
bool copy_chunk(const std::vector<std::uint8_t>& input, std::size_t start, std::vector<std::uint8_t>& output) {
    PORK_PRE(start <= input.size() && output.size() == input.size());
    PORK_POST(bool, true);
    for (std::size_t k = 0; k < chunk; ++k) {
        if (k >= input.size() - start) return true;
        output[start + k] = input[start + k];
    }
    return true;
}

// By induction the invariant fails; unrolled (the proof Silver falls back
// on) the second call's precondition fails, which is the finding.
// rules: SLV-125
// expect: stone: not silver: precondition of 'phase2::copy_chunk'
bool copy_all(const std::vector<std::uint8_t>& input, std::vector<std::uint8_t>& output) {
    PORK_PRE(output.size() == input.size());
    for (std::size_t start = 0; start < input.size(); start += chunk) {
        if (!copy_chunk(input, start, output)) return false;
    }
    return true;
}

// A bit position carried by reference, bounded by the position.
// rules: SLV-17
// expect: silver
bool advance_chunk(std::size_t start, std::uint64_t& cursor) {
    PORK_PRE(start <= 4096 && cursor <= start * 8);
    PORK_POST(bool, cursor <= (start + chunk) * 8);
    cursor += chunk * 8;
    return true;
}

// rules: SLV-125
// expect: silver: assuming
std::uint64_t advance_all(const std::vector<std::uint8_t>& input) {
    PORK_PRE(input.size() <= 4096);
    std::uint64_t cursor = 0;
    for (std::size_t start = 0; start < input.size(); start += chunk) {
        if (!advance_chunk(start, cursor)) break;
    }
    return cursor;
}

// The loop runs up to the size of what the round writes. fill_chunk's
// contract keeps that size, so the loop goes by induction as well (574 has
// a step without it, which is unrolled).
// rules: SLV-17
// expect: silver: assuming
bool fill_chunk(std::vector<std::uint8_t>& output, std::size_t start) {
    PORK_PRE(start <= output.size());
    PORK_POST(bool, output.size() == PORK_OLD(output.size()));
    for (std::size_t k = 0; k < chunk; ++k) {
        if (k >= output.size() - start) return true;
        output[start + k] = 7;
    }
    return true;
}

// rules: SLV-125
// expect: silver: assuming
bool fill_all(std::vector<std::uint8_t>& output) {
    for (std::size_t start = 0; start < output.size(); start += chunk) {
        if (!fill_chunk(output, start)) return false;
    }
    return true;
}

}  // namespace phase2
