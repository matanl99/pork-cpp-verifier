// pork-args: --silver
//
// SLV-130 for std::span: a std::span<T> or std::span<const T> parameter of
// integers that the function uses in place (size, empty, [], at, front,
// back, subspan, first, last, passed on as a span to a function of the
// program) is proved in model B too, where its data is an object of exactly
// size elements: the proof holds for every size, also when the function
// writes the elements. A span of other elements, or a span copied into a
// container, keeps the bound. An error found only in model B is an error.

// std-trust: builtin
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>
#include <span>
#include <vector>

namespace spanb {

using Bytes = std::span<const std::uint8_t>;

// A read at a position the function computes and checks.
// rules: SLV-130
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
std::uint8_t mirrored(Bytes s, std::size_t k) {
    if (k >= s.size()) return 0;
    return s[s.size() - 1 - k];
}

// rules: SLV-130
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
std::uint8_t ends(Bytes s) {
    if (s.empty()) return 0;
    return static_cast<std::uint8_t>(s.front() ^ s.back());
}

// Passed on to a function of the program, and a part of it.
// rules: SLV-130
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
std::uint8_t tail_mirrored(Bytes s, std::size_t k) {
    if (s.empty()) return 0;
    return mirrored(s.subspan(1), k);
}

// The check of the position is what the proof needs; without it the read
// falls outside for any size.
// rules: SLV-15
// expect: stone: not silver: precondition of 'std::span::operator[]': index < size()
std::uint8_t mirrored_unchecked(Bytes s, std::size_t k) {
    return s[s.size() - 1 - k];
}

// An error that only a span above the model's bound reaches.
// rules: SLV-130
// expect: stone: not silver: precondition of 'std::span::operator[]': index < size() at 642_silver_span_any_size.cpp:57 (+1 more) (with a std::span of any size)
std::uint8_t past_the_end_when_long(Bytes s) {
    if (s.size() > 40) return s[s.size()];
    return 0;
}

// Copied into a vector: the bound stays.
// rules: SLV-128
// expect: silver: assuming std::allocator::allocator, std::span size <= 16
std::size_t copied(Bytes s) {
    std::vector<std::uint8_t> v(s.begin(), s.end());
    return v.size();
}

// bool elements need a valid value: the bound stays.
// rules: SLV-128
// expect: silver: assuming std::span size <= 16
bool first_flag(std::span<const bool> s) {
    return !s.empty() && s[0];
}

// A writable span written in place, also through a part passed on.
// rules: SLV-130
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
void mark_ends(std::span<int> s) {
    if (s.empty()) return;
    s.front() = 1;
    s.back() = 2;
}

// rules: SLV-130
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
void mark_tail(std::span<int> s, std::size_t k) {
    if (k >= s.size()) return;
    s[k] = 3;
    mark_ends(s.subspan(k + 1));
}

// A write that only a span above the model's bound reaches.
// rules: SLV-130
// expect: stone: not silver: precondition of 'std::span::operator[]': index < size() at 642_silver_span_any_size.cpp:97 (+1 more) (with a std::span of any size)
void write_past_end_when_long(std::span<int> s) {
    if (s.size() > 40) s[s.size()] = 0;
}

// A loop that writes the span's elements is proved by induction (SLV-125):
// a later round starts from any values of them, so it holds for every size.
// rules: SLV-125, SLV-130
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
void fill_ones(std::span<int> s) {
    for (int& x : s) x = 1;
}

// rules: SLV-125, SLV-130
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
void ramp(std::span<std::uint8_t> s) {
    for (std::size_t i = 0; i < s.size(); ++i) s[i] = static_cast<std::uint8_t>(i);
}

// The round writes one past its position.
// rules: SLV-125, SLV-130
// expect: stone: not silver: precondition of 'std::span::operator[]': index < size()
void shift_out(std::span<int> s) {
    for (std::size_t i = 0; i < s.size(); ++i) s[i + 1] = 0;
}

// A round reads an element that may be zero, through the loop variable.
// rules: SLV-125, SLV-130
// expect: stone: not silver: division by zero
void invert(std::span<int> s) {
    for (int& x : s) x = 100 / x;
}

// bool elements need a valid value: a writable span of them keeps the bound.
// rules: SLV-128
// expect: silver: assuming std::span size <= 16
void set_first_flag(std::span<bool> s) {
    if (!s.empty()) s[0] = true;
}

// Index 24 needs more than the default capacity of 24. The induction
// step must forget the initial 1 even when the span exceeds PORK_CAP:
// the first iteration has already written zero through the same span.
// rules: SLV-125, SLV-130
// expect: stone: not silver: division by zero
void divide_by_previous(std::span<int> s) {
    if (s.empty()) return;
    s[0] = 1;
    for (std::size_t i = 0; i < s.size(); ++i)
        s[i] = i >= 24 ? 100 / s[0] : 0;
}

}  // namespace spanb
