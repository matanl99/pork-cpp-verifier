// pork-args: --silver --unwind=3
//
// SLV-125, range-for: `for (T x : data) <round>` goes by induction over the
// step's contract like the counted loops, with x as the element of the
// round. When the proof by induction fails, the function is proved again
// with the loop unrolled; with --unwind=3 an unrolled loop over up to 16
// elements stops at `loop proof reached the unrolling limit of 3 steps`, so the findings
// below are those of the induction proof, and a loop over two elements is
// proved unrolled.

// std-trust: builtin
#include <array>
#include <cassert>
#include <cstdint>
#include <pork/annotations.hpp>
#include <string_view>
#include <vector>

namespace phase3 {

// rules: SLV-17
// expect: silver
std::uint32_t scramble(std::uint32_t mixed, std::uint8_t octet) {
    PORK_POST(std::uint32_t, true);
    return (mixed ^ octet) * 0x01000193u;
}

// A fold whose step has no precondition.
// rules: SLV-125
// expect: silver: assuming
std::uint32_t frame_digest(const std::vector<std::uint8_t>& frame) {
    std::uint32_t mixed = 0x811C9DC5u;
    for (std::uint8_t octet : frame) mixed = scramble(mixed, octet);
    return mixed;
}

// rules: SLV-17
// expect: silver
bool plain_glyph(char ch) {
    PORK_POST(bool, true);
    return ch >= ' ' && ch <= '~';
}

// A search that leaves the function.
// rules: SLV-125
// expect: silver: assuming
bool only_plain_glyphs(std::string_view label) {
    for (char ch : label)
        if (!plain_glyph(ch)) return false;
    return true;
}

struct Span2 {
    int lo_edge;
    int hi_edge;
};
struct Reading {
    int gauge;
};

// The precondition on the state is kept by the postcondition: an invariant.
// rules: SLV-17
// expect: silver
Span2 widen(Span2 range, const Reading& r) {
    PORK_PRE(range.lo_edge <= range.hi_edge);
    PORK_POST(Span2 wider, wider.lo_edge <= wider.hi_edge);
    if (r.gauge < range.lo_edge) range.lo_edge = r.gauge;
    if (r.gauge > range.hi_edge) range.hi_edge = r.gauge;
    return range;
}

// rules: SLV-125
// expect: silver: assuming
Span2 reading_range(const std::vector<Reading>& readings) {
    Span2 range{0, 0};
    for (const Reading& r : readings) range = widen(range, r);
    assert(range.lo_edge <= range.hi_edge);
    return range;
}

struct Tally {
    int seen;
};

// rules: SLV-17
// expect: silver
Tally note_one(Tally t, std::uint8_t sample) {
    PORK_PRE(t.seen < 1000);
    PORK_POST(Tally next, next.seen == t.seen + 1);
    (void)sample;
    return Tally{t.seen + 1};
}

// The precondition alone is not an invariant, but seen counts the rounds
// (the postcondition moves it by one), so seen == the elements done. With
// 1000 samples or more note_one's precondition fails: model B (SLV-130)
// covers vectors of any size.
// rules: SLV-125, SLV-130
// expect: stone: not silver (error): loop invariant: the postcondition of 'phase3::note_one' keeps its precondition
Tally tally_samples(const std::vector<std::uint8_t>& samples) {
    Tally running{0};
    for (std::uint8_t s : samples) running = note_one(running, s);
    return running;
}

// rules: SLV-125
// expect: silver: assuming
Tally tally_few_samples(const std::vector<std::uint8_t>& samples) {
    PORK_PRE(samples.size() < 1000);
    Tally running{0};
    for (std::uint8_t s : samples) running = note_one(running, s);
    return running;
}

// rules: SLV-17
// expect: silver
int halved(int gauge) {
    PORK_PRE(gauge >= 0);
    PORK_POST(int, true);
    return gauge / 2;
}

// The precondition is about the element, which the data does not promise.
// rules: SLV-125
// expect: stone: not silver: precondition of 'phase3::halved'
int last_halved(const std::vector<int>& levels) {
    int halved_tail = 0;
    for (int gauge : levels) halved_tail = halved(gauge);
    return halved_tail;
}

// rules: SLV-17
// expect: silver
int higher(int a, int b) {
    PORK_POST(int top, top >= a && top >= b);
    return b > a ? b : a;
}

// After an induction loop only the last round's postcondition is known
// (top >= the havocked state), so the assertion fails by induction; the
// loop over two elements is proved unrolled.
// rules: SLV-125
// expect: silver: assuming
int peak_of_pair(const std::array<int, 2>& pair, int floor) {
    int best = floor;
    for (int v : pair) best = higher(best, v);
    assert(best >= floor);
    return best;
}

}  // namespace phase3
