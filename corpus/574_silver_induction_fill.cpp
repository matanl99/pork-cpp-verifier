// pork-args: --silver --unwind=3
//
// SLV-125: a round may write the container of the loop's condition (pass it
// to a T& parameter of step) when step's contract keeps its size, with
// PORK_UNCHANGED(v.size()) or a conjunct v.size() == PORK_OLD(v.size()) of
// PORK_POST. The round changes elements, the condition stays, and k still
// runs up to the same size. The usual shape: filling out[k] for every k.
//
// With --unwind=3, a loop that is unrolled over a vector is the finding
// `loop proof reached the unrolling limit of 3 steps`; a loop proved by induction needs
// no rounds.

// std-trust: builtin
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>
#include <vector>

namespace fill {

// Writes k squared to out[k].
// rules: SLV-17
// expect: silver: assuming
bool put_square(std::size_t k, std::vector<std::uint32_t>& out) {
    PORK_PRE(k < out.size());
    PORK_POST(bool, out.size() == PORK_OLD(out.size()));
    const auto low = static_cast<std::uint32_t>(k & 0xFFFFU);
    out[k] = low * low;
    return true;
}

// rules: SLV-125
// expect: silver: assuming
bool squares(std::vector<std::uint32_t>& out) {
    for (std::size_t k = 0; k < out.size(); ++k) {
        if (!put_square(k, out)) return false;
    }
    return true;
}

// The size kept with PORK_UNCHANGED, a void step (SLV-125 still wants a
// PORK_POST on the step).
// rules: SLV-17
// expect: silver: assuming
void halve_at(std::size_t k, std::vector<std::uint8_t>& levels) {
    PORK_PRE(k < levels.size());
    PORK_POST(void, true);
    PORK_UNCHANGED(levels.size());
    levels[k] = static_cast<std::uint8_t>(levels[k] / 2);
}

// rules: SLV-125
// expect: silver: assuming
void halve_all(std::vector<std::uint8_t>& levels) {
    for (std::size_t k = 0; k < levels.size(); ++k) halve_at(k, levels);
}

// A reader: the round takes the next byte of `source` at `next_at` into
// target[k]. The size conjunct written the other way round.
// rules: SLV-17
// expect: silver: assuming
bool take_next(const std::vector<std::uint8_t>& source, std::size_t k, std::vector<std::uint8_t>& target,
               std::size_t& next_at) {
    PORK_PRE(k < target.size());
    PORK_POST(bool, PORK_OLD(target.size()) == target.size());
    if (next_at >= source.size()) return false;
    target[k] = static_cast<std::uint8_t>(source[next_at] ^ 0x5A);
    next_at += 1;
    return true;
}

// rules: SLV-125
// expect: silver: assuming
bool unmask(const std::vector<std::uint8_t>& source, std::vector<std::uint8_t>& target) {
    std::size_t next_at = 0;
    for (std::size_t k = 0; k < target.size(); ++k) {
        if (!take_next(source, k, target, next_at)) return false;
    }
    return true;
}

// Without the size in the contract the round may change the condition: not
// the form, so the loop is unrolled as before, with a note that names the
// line to add (HLP-KEPT-SIZE-1).
// rules: SLV-17
// expect: silver: assuming
bool mark_at(std::size_t k, std::vector<std::uint8_t>& flags) {
    PORK_PRE(k < flags.size());
    PORK_POST(bool, true);
    flags[k] = 1;
    return true;
}

// rules: SLV-125
// expect: stone: not silver: loop proof reached the unrolling limit of 3 steps
bool mark_all(std::vector<std::uint8_t>& flags) {
    for (std::size_t k = 0; k < flags.size(); ++k) {
        // expect-note: 'fill::mark_at' gets 'flags', the container of the loop's condition, by reference, and its contract does not keep the size; add 'PORK_UNCHANGED(flags.size());'
        if (!mark_at(k, flags)) return false;
    }
    return true;
}

// A contract that claims the size but whose body grows the vector: the step
// is not proved, and the loop relies on it.
// rules: SLV-17
// expect: stone: not silver: postcondition
bool append_at(std::size_t k, std::vector<std::uint8_t>& items) {
    PORK_PRE(k < items.size());
    PORK_POST(bool, items.size() == PORK_OLD(items.size()));
    items.push_back(static_cast<std::uint8_t>(k & 0xFF));
    return true;
}

// rules: SLV-125
// expect: stone: not silver: relies on the unproven postcondition
bool append_all(std::vector<std::uint8_t>& items) {
    for (std::size_t k = 0; k < items.size(); ++k) {
        if (!append_at(k, items)) return false;
    }
    return true;
}

}  // namespace fill
