// pork-args: --silver --unwind=3
//
// SLV-125, counted loops in more forms: the step of k may be `++k`, `k++`,
// `k += M` or `k = k + M`, and a while loop counts like a for loop when k
// is declared with a constant right before it and the body is the round
// followed by the step of k. k lives on after a while loop with the value
// it ends with. With --unwind=3 a loop over up to 16 elements that is
// unrolled stops at `loop proof reached the unrolling limit of 3 steps`.

// std-trust: builtin
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>
#include <vector>

namespace counted {

// rules: SLV-17
// expect: silver: assuming
std::uint32_t stir(std::uint32_t churn, const std::vector<std::uint8_t>& cells, std::size_t probe) {
    PORK_PRE(probe < cells.size());
    PORK_POST(std::uint32_t, true);
    return (churn ^ cells[probe]) * 0x01000193u;
}

// rules: SLV-125
// expect: silver: assuming
std::uint32_t stir_for(const std::vector<std::uint8_t>& cells) {
    std::uint32_t churn = 0x811C9DC5u;
    for (std::size_t probe = 0; probe < cells.size(); ++probe) churn = stir(churn, cells, probe);
    return churn;
}

// rules: SLV-125
// expect: silver: assuming
std::uint32_t stir_while(const std::vector<std::uint8_t>& cells) {
    std::uint32_t churn = 0x811C9DC5u;
    std::size_t probe = 0;
    while (probe < cells.size()) {
        churn = stir(churn, cells, probe);
        probe = probe + 1;
    }
    return churn;
}

// After the loop probe is where it stopped: the size, with a step of one.
// rules: SLV-125
// expect: silver: assuming
std::size_t stir_count(const std::vector<std::uint8_t>& cells) {
    std::uint32_t churn = 0x811C9DC5u;
    std::size_t probe = 0;
    while (probe < cells.size()) {
        churn = stir(churn, cells, probe);
        probe++;
    }
    assert(probe == cells.size());
    return probe + churn % 2;
}

// A statement stands between the declaration of probe and the loop: not the
// counted form, the loop is unrolled.
// rules: SLV-125
// expect: stone: not silver: loop proof reached the unrolling limit of 3 steps
std::uint32_t stir_shifted(const std::vector<std::uint8_t>& cells) {
    std::uint32_t churn = 0x811C9DC5u;
    std::size_t probe = 0;
    churn ^= 0x5Au;
    while (probe < cells.size()) {
        churn = stir(churn, cells, probe);
        ++probe;
    }
    return churn;
}

}  // namespace counted
