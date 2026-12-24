// pork-args: --silver --unwind=3
//
// SLV-125, counting fields: when step's postcondition moves an integer
// field of the state by a constant each round (`r.f == st.f + C`, or
// `w.f == PORK_OLD(w.f) + C` for a T& argument), or the integer state
// itself, the loop invariant also has f == f0 + C * rounds, f0 its value
// before the loop. A precondition that bounds f (a fill level) then
// follows from the position. With --unwind=3 an unrolled loop over up to
// 16 elements stops at `loop proof reached the unrolling limit of 3 steps`.

// std-trust: builtin
#include <array>
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>
#include <vector>

namespace counting {

struct Shelf {
    std::array<int, 24> slots;
    int used;
};

// rules: SLV-17
// expect: silver: assuming
void stash(Shelf& shelf, int item) {
    PORK_PRE(shelf.used >= 0 && shelf.used < 24);
    PORK_POST(void, shelf.used == PORK_OLD(shelf.used) + 1);
    shelf.slots[static_cast<std::size_t>(shelf.used)] = item;
    shelf.used += 1;
}

// used == the items stashed, below 24.
// rules: SLV-125
// expect: silver: assuming
void stash_all(const std::vector<int>& items, Shelf& shelf) {
    PORK_PRE(shelf.used == 0 && items.size() <= 24);
    for (int item : items) stash(shelf, item);
}

// One slot is taken before: 24 items do not fit.
// rules: SLV-125
// expect: stone: not silver: loop invariant: the postcondition of 'counting::stash' keeps its precondition
void stash_after_one(const std::vector<int>& items, Shelf& shelf) {
    PORK_PRE(shelf.used == 1 && items.size() <= 24);
    for (int item : items) stash(shelf, item);
}

// rules: SLV-17
// expect: silver
std::size_t tick(std::size_t ticks, int item) {
    PORK_PRE(ticks < 100);
    PORK_POST(std::size_t next, next == ticks + 1);
    (void)item;
    return ticks + 1;
}

// The integer state counts the rounds. With 100 items or more tick's
// precondition fails: model B (SLV-130) covers vectors of any size.
// rules: SLV-125, SLV-130
// expect: stone: not silver (error): loop invariant: the postcondition of 'counting::tick' keeps its precondition
std::size_t ticks_for(const std::vector<int>& items) {
    std::size_t ticks = 0;
    for (int item : items) ticks = tick(ticks, item);
    return ticks;
}

// rules: SLV-125
// expect: silver: assuming
std::size_t ticks_for_few(const std::vector<int>& items) {
    PORK_PRE(items.size() < 100);
    std::size_t ticks = 0;
    for (int item : items) ticks = tick(ticks, item);
    return ticks;
}

// rules: SLV-17
// expect: silver: assuming
std::size_t tick_at(std::size_t ticks, const std::vector<int>& items, std::size_t at) {
    PORK_PRE(ticks < 9 && at < items.size());
    PORK_POST(std::size_t next, next == ticks + 1);
    return items[at] < 0 ? ticks + 1 : 1 + ticks;
}

// Every second item: at most 8 rounds over 16 items, so ticks stays below 9.
// rules: SLV-125
// expect: silver: assuming
std::size_t ticks_every_second(const std::vector<int>& items) {
    PORK_PRE(items.size() <= 16);
    std::size_t ticks = 0;
    for (std::size_t at = 0; at < items.size(); at += 2) ticks = tick_at(ticks, items, at);
    return ticks;
}

// rules: SLV-17
// expect: silver
std::size_t tick_some(std::size_t ticks, int item) {
    PORK_PRE(ticks < 100);
    PORK_POST(std::size_t next, next >= ticks);
    return item > 0 && ticks < 99 ? ticks + 1 : ticks;
}

// The postcondition does not say by how much: no counting field, and the
// precondition alone is not an invariant. Unrolled (the fallback) the
// second call's precondition fails already, which is the finding.
// rules: SLV-125
// expect: stone: not silver: precondition of 'counting::tick_some'
std::size_t ticks_some(const std::vector<int>& items) {
    std::size_t ticks = 0;
    for (int item : items) ticks = tick_some(ticks, item);
    return ticks;
}

}  // namespace counting
