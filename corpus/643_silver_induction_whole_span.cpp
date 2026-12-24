// pork-args: --silver --unwind=3
//
// SLV-125, SLV-129: the container of the loop's condition may be a
// std::span<T> passed whole, by value, to the step: the round writes its
// elements, the caller's span and its size stay. The loop is proved by
// induction (with --unwind=3 an unrolled loop would stop at the bound). A
// span of integers used in place has any size (SLV-130), the step's and the
// loop's alike. Another
// writable span passed whole is not this form: the loop is unrolled, with a
// note on stderr that says why (HLP-WHOLE-SPAN-1).

// std-trust: builtin
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>
#include <span>

namespace wholespan {

using Byte = std::uint8_t;

// rules: SLV-17
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
bool put_low(std::size_t k, std::span<Byte> out) {
    PORK_PRE(k < out.size());
    PORK_POST(bool, true);
    out[k] = static_cast<Byte>(k & 0xFFU);
    return true;
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
bool fill_low(std::span<Byte> out) {
    for (std::size_t k = 0; k < out.size(); ++k)
        if (!put_low(k, out)) return false;
    return true;
}

// A void step, the round a plain call.
// rules: SLV-17
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
void halve(std::size_t k, std::span<Byte> levels) {
    PORK_PRE(k < levels.size());
    PORK_POST(void, true);
    levels[k] = static_cast<Byte>(levels[k] / 2);
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
void halve_all(std::span<Byte> levels) {
    for (std::size_t k = 0; k < levels.size(); ++k) halve(k, levels);
}

// The step reads another span and writes the span of the condition.
// rules: SLV-17
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
bool copy_at(std::size_t k, std::span<const Byte> from, std::span<Byte> to) {
    PORK_PRE(k < to.size());
    PORK_POST(bool, true);
    if (k >= from.size()) return false;
    to[k] = from[k];
    return true;
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
bool copy_all(std::span<const Byte> from, std::span<Byte> to) {
    for (std::size_t k = 0; k < to.size(); ++k)
        if (!copy_at(k, from, to)) return false;
    return true;
}

// rules: SLV-17
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
bool copy_if_room(std::size_t k, std::span<const Byte> from, std::span<Byte> to) {
    PORK_PRE(true);
    PORK_POST(bool, true);
    if (k >= from.size() || k >= to.size()) return false;
    to[k] = from[k];
    return true;
}

// The loop runs over from, the step writes to whole: not the form.
// rules: SLV-125
// expect: stone: not silver: loop proof reached the unrolling limit of 3 steps
bool copy_by_source(std::span<const Byte> from, std::span<Byte> to) {
    for (std::size_t k = 0; k < from.size(); ++k)
        // expect-note: the loop is unrolled, not proved by induction (SLV-125): 'to', a std::span whose elements 'wholespan::copy_if_room' may write, is passed whole
        if (!copy_if_room(k, from, to)) return false;
    return true;
}

}  // namespace wholespan

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"wholespan::fill_low", [] {
       wholespan::Byte b[3] = {9, 9, 9};
       return wholespan::fill_low(b) && b[0] == 0 && b[2] == 2 ? 0 : 1;
     }},
    {"wholespan::copy_all", [] {
       const wholespan::Byte a[2] = {4, 5};
       wholespan::Byte b[2] = {0, 0};
       return wholespan::copy_all(a, b) && b[1] == 5 ? 0 : 1;
     }})
#endif
