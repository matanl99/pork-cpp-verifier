// pork-args: --silver
//
// SLV-125 with a fixed bound: a loop `k < E` or `k + C <= E` is proved by
// induction when E is a constant, an integer variable that the round does
// not write, x.size() of one, or + - * / of these, and k a std::size_t.
// The arrays have 4096 elements, far more rounds than --unwind: an unrolled
// loop stops at the model's bound.

// std-trust: builtin
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <pork/annotations.hpp>

namespace bounds {

constexpr std::size_t kSize = 4096;
constexpr std::size_t kWidth = 64;
using Plane = std::array<std::uint8_t, kSize>;

// rules: SLV-17
// expect: silver: assuming
void invert_at(Plane& p, std::size_t k) {
    PORK_PRE(k < p.size());
    PORK_POST(void, true);
    p[k] = static_cast<std::uint8_t>(255 - p[k]);
}

// A length n from the caller.
// rules: SLV-125
// expect: silver: assuming
void invert_first(Plane& p, std::size_t n) {
    PORK_PRE(n <= p.size());
    for (std::size_t k = 0; k < n; ++k) invert_at(p, k);
}

// A constant over a std::array.
// rules: SLV-125
// expect: silver: assuming
void invert_all(Plane& p) {
    for (std::size_t k = 0; k < kSize; ++k) invert_at(p, k);
}

// rules: SLV-17
// expect: silver: assuming
bool swap_at(Plane& p, std::size_t k) {
    PORK_PRE(k < p.size() / 2);
    PORK_POST(bool, true);
    std::uint8_t t = p[k];
    p[k] = p[p.size() - 1 - k];
    p[p.size() - 1 - k] = t;
    return true;
}

// Half of the array: the bound is an expression.
// rules: SLV-125
// expect: silver: assuming
void reverse(Plane& p) {
    for (std::size_t k = 0; k < p.size() / 2; ++k)
        if (!swap_at(p, k)) break;
}

// rules: SLV-17
// expect: silver: assuming
void clear_row(Plane& p, std::size_t row) {
    PORK_PRE(row < kSize / kWidth);
    PORK_POST(void, true);
    for (std::size_t x = 0; x < kWidth; ++x) p[row * kWidth + x] = 0;
}

// Rows: the step gets the row.
// rules: SLV-125
// expect: silver: assuming
void clear(Plane& p) {
    for (std::size_t row = 0; row < kSize / kWidth; ++row) clear_row(p, row);
}

// rules: SLV-17
// expect: silver: assuming
void average_at(const Plane& in, Plane& out, std::size_t k) {
    PORK_PRE(k < in.size() - 1);
    PORK_POST(void, true);
    out[k] = static_cast<std::uint8_t>((in[k] + in[k + 1]) / 2);
}

// A stencil: the condition's margin 2 is not the step 1.
// rules: SLV-125
// expect: silver: assuming
void average(const Plane& in, Plane& out, std::size_t n) {
    PORK_PRE(n <= in.size());
    for (std::size_t k = 0; k + 2 <= n; ++k) average_at(in, out, k);
}

// rules: SLV-17
// expect: silver
void invert_raw_at(std::uint8_t (&a)[kSize], std::size_t k) {
    PORK_PRE(k < kSize);
    PORK_POST(void, true);
    a[k] = static_cast<std::uint8_t>(255 - a[k]);
}

// A C array, which has no size(): the constant.
// rules: SLV-125
// expect: silver
void invert_raw(std::uint8_t (&a)[kSize]) {
    for (std::size_t k = 0; k < kSize; ++k) invert_raw_at(a, k);
}

// --- not taken: the loop is unrolled ------------------------------------

// rules: SLV-17
// expect: silver
void lower_to(std::size_t& n, std::size_t k) {
    PORK_PRE(k < n);
    PORK_POST(void, true);
    if (n > k + 1) n = n - 1;
}

// The round writes the bound.
// rules: SLV-125, SLV-16
// expect: stone: not silver (model limit): loop proof reached the unrolling limit of
std::size_t shrink(std::size_t n) {
    for (std::size_t k = 0; k < n; ++k) lower_to(n, k);
    return n;
}

struct Count {
    std::size_t n;
};

// rules: SLV-17
// expect: silver
Count bump(Count c, std::size_t k) {
    PORK_PRE(c.n == k && k < kSize);
    PORK_POST(Count r, r.n == k + 1);
    return Count{c.n + 1};
}

// rules: SLV-125
// expect: silver
std::size_t count_all() {
    Count c{0};
    for (std::size_t k = 0; k < kSize; ++k) c = bump(c, k);
    return c.n;
}

// k is an int, not a std::size_t.
// rules: SLV-125, SLV-16
// expect: stone: not silver (model limit): loop proof reached the unrolling limit of
std::size_t count_signed() {
    Count c{0};
    for (int k = 0; k < 4096; ++k) c = bump(c, static_cast<std::size_t>(k));
    return c.n;
}

}  // namespace bounds
