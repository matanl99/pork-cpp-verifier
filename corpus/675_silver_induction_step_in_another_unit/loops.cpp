// pork-args: --silver --unwind=3
//
// SLV-125 with the step in another unit: what the induction needs of the
// step (its precondition as the invariant, what its postcondition keeps
// and counts) comes from the step's own unit. The arrays have 4096
// elements and --unwind=3: an unrolled loop stops at `loop proof reached
// the unrolling limit of 3 steps`.

// std-trust: builtin
#include "steps.hpp"

namespace other_unit {

// rules: SLV-125
// expect: silver: assuming std::array
void invert_here(Plane& p) {
    for (std::size_t k = 0; k < p.size(); ++k) invert_at(p, k);
}

// rules: SLV-125
// expect: silver: assuming std::array
std::uint64_t total_here(const Plane& p) {
    Total t{0};
    for (std::size_t k = 0; k < p.size(); ++k)
        if (!add_at(p, k, t)) break;
    return t.sum;
}

// A counting field: used == the items stashed, below 24.
// rules: SLV-125
// expect: silver: assuming
void stash_all(const std::vector<int>& items, Shelf& shelf) {
    PORK_PRE(shelf.used == 0 && items.size() <= 24);
    for (int item : items) stash(shelf, item);
}

// One slot is taken before: 24 items do not fit.
// rules: SLV-125
// expect: stone: not silver: loop invariant: the postcondition of 'other_unit::stash' keeps its precondition
void stash_after_one(const std::vector<int>& items, Shelf& shelf) {
    PORK_PRE(shelf.used == 1 && items.size() <= 24);
    for (int item : items) stash(shelf, item);
}

// The integer state counts the rounds.
// rules: SLV-125
// expect: silver: assuming
std::size_t ticks_for(const std::vector<int>& items) {
    PORK_PRE(items.size() <= 50);
    std::size_t ticks = 0;
    for (int item : items) ticks = tick(ticks, item);
    return ticks;
}

// The step's contract keeps the size: the loop may write its data.
// rules: SLV-125
// expect: silver: assuming std::vector size <= PTRDIFF_MAX
void clear_all(std::vector<std::uint8_t>& v) {
    for (std::size_t k = 0; k < v.size(); ++k) clear_at(v, k);
}

// A method of the class whose step is defined in the other unit.
// rules: SLV-125
// expect: silver: assuming std::array
void Frame::invert() {
    for (std::size_t k = 0; k < pixels_.size(); ++k) invert_at(k);
}

// rules: SLV-125
// expect: silver: assuming std::array
std::uint64_t Frame::brightness() const {
    Total t{0};
    for (std::size_t k = 0; k < pixels_.size(); ++k)
        if (!add_at(k, t)) break;
    return t.sum;
}

}  // namespace other_unit
