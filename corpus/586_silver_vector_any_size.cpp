// pork-args: --silver
//
// SLV-130: a std::vector of integers that a function only takes by
// reference and uses in place (size, empty, [], at, front, back, passed on by
// reference or as a span) is proved in model B too, where its data is an
// object of its own of exactly size elements: the proof then holds for every
// size. A copy, a new vector, a change of size or a loop over the vector that
// is unrolled keeps the bound of model A; a loop proved by induction
// (SLV-125) does not. An error found only in model B is an error.

// std-trust: builtin
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

namespace anysize {

using Bytes = std::vector<std::uint8_t>;

struct Cursor {
    std::size_t at = 0;
};

// rules: SLV-130
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
void put_two(Bytes& out, std::size_t at) {
    PORK_PRE(at < out.size() && out.size() - at >= 2);
    PORK_UNCHANGED(out.size());
    out[at] = 1;
    out[at + 1] = 2;
}

// Passed on by reference, with PORK_POST capturing by reference.
// rules: SLV-130
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
bool put_at(Bytes& out, const Cursor& c) {
    PORK_POST(bool r, !r || c.at < out.size());
    if (c.at >= out.size() || out.size() - c.at < 2) {
        return false;
    }
    put_two(out, c.at);
    return true;
}

// rules: SLV-130
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
std::uint8_t middle_of(const Bytes& v) {
    return v.empty() ? 0 : v[v.size() / 2];
}

// rules: SLV-130
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
std::uint8_t last_via_span(const Bytes& v) {
    std::span<const std::uint8_t> s(v);
    return s.empty() ? 0 : s.back();
}

// Writing one vector leaves another alone.
// rules: SLV-130
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
int write_one_read_other(Bytes& a, const Bytes& b) {
    if (a.empty() || b.empty() || b.front() == 0) {
        return 0;
    }
    a[0] = 0;
    return 10 / b.front();
}

// The write reaches the caller's vector.
// rules: SLV-130
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
void clear_first(Bytes& v) {
    if (!v.empty()) {
        v[0] = 0;
    }
}

// rules: SLV-130
// expect: stone: not silver: division by zero
int clear_then_divide(Bytes& v) {
    if (v.empty()) {
        return 0;
    }
    clear_first(v);
    return 10 / v[0];
}

// put_two's contract keeps the size but says nothing about the bytes.
// rules: SLV-130
// expect: stone: not silver: division by zero
int contract_then_divide(Bytes& out, std::size_t at) {
    if (at >= out.size() || out.size() - at < 2) {
        return 0;
    }
    put_two(out, at);
    return 10 / out[at];
}

// Fine up to the bound of model A, wrong above 2^31 elements.
// rules: SLV-130
// expect: stone: not silver: arithmetic overflow on signed -
int last_index(const Bytes& v) {
    return v.empty() ? -1 : static_cast<int>(v.size()) - 1;
}

// A loop over every element, proved by induction: no bound.
// rules: SLV-130, SLV-125
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
unsigned sum_of(const Bytes& v) {
    unsigned s = 0;
    for (std::size_t i = 0; i < v.size(); ++i) {
        s += v[i];
    }
    return s;
}

// A copy keeps the bound (in model B it would share the data).
// rules: SLV-130
// expect: silver: assuming std::vector size <= 16
std::uint8_t first_of_copy(const Bytes& v) {
    Bytes w = v;
    return w.empty() ? 0 : w[0];
}

// So does a capture by copy.
// rules: SLV-130
// expect: silver: assuming std::vector size <= 16
int captured_copy(const Bytes& v) {
    auto f = [v]() { return v.empty() ? 0 : 1; };
    return f();
}

// A vector of bool keeps the bound (its elements need an assumption each).
// rules: SLV-130
// expect: silver: assuming std::vector size <= 16
bool first_flag(const std::vector<bool>& v) {
    return !v.empty() && v[0];
}

// A vector as an element of std::tuple (a template parameter pack) is
// another vector of the function, as in std::pair: the bound stays.
// rules: SLV-130
// expect: silver: assuming std::pair::operator=, std::pair::pair, std::vector size <= 16
void reset_pair(Bytes& out, std::pair<Bytes, int>& other) {
    PORK_PRE(out.size() >= 1);
    out[0] = 1;
    other = std::pair<Bytes, int>{};
}
// rules: SLV-130
// expect: silver: assuming std::tuple::operator=, std::tuple::tuple, std::vector size <= 16
void reset_tuple(Bytes& out, std::tuple<Bytes, int>& other) {
    PORK_PRE(out.size() >= 1);
    out[0] = 1;
    other = std::tuple<Bytes, int>{};
}

// A line that only a vector above the bound of model A reaches is proved
// in model B: the error there is found, and without one the function is
// silver for every size.
// rules: SLV-130, SLV-70
// expect: stone: not silver: precondition of 'std::vector::operator[]': index < size() at 586_silver_vector_any_size.cpp:167 (prove it, or use at() to throw std::out_of_range instead) (+1 more) (with a std::vector of any size)
int big_only(const Bytes& v) {
    if (v.size() >= 64) return v[64];
    return 0;
}
// rules: SLV-130, SLV-70
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
int big_last(const Bytes& v) {
    if (v.size() >= 64) return v[63];
    return 0;
}
// rules: SLV-130, SLV-70
// expect: stone: not silver: division by zero in 7 / zero at 586_silver_vector_any_size.cpp:181 (with a std::vector of any size)
// expect[esbmc]: stone: not silver: division by zero at 586_silver_vector_any_size.cpp:181 (with a std::vector of any size)
int exactly_300(const Bytes& v) {
    int zero = 0;
    if (v.size() == 300) return 7 / zero;
    return 1;
}
// The loop is proved by induction, in model B too: above 2^31 elements the
// sum overflows.
// rules: SLV-130, SLV-125
// expect: stone: not silver (error): arithmetic overflow on signed + in s
// expect[esbmc]: stone: not silver (error): arithmetic overflow on signed + at 586_silver_vector_any_size.cpp:192 (with a std::vector of any size)
int big_sum(const Bytes& v) {
    int s = 0;
    if (v.size() < 64) return 0;
    for (std::size_t i = 0; i < v.size(); ++i) s += v[i] & 1;
    return s;
}

// Preconditions that ask for more elements than model A holds (SLV-20):
// model B tests them and proves the function.
// rules: SLV-20, SLV-130
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
int at_least_54(const std::vector<int>& s) {
    PORK_PRE(s.size() >= 54);
    return s[53];
}

// rules: SLV-20, SLV-130
// expect: stone: not silver: precondition of 'std::vector::operator[]': index < size()
int at_least_54_wrong(const std::vector<int>& s) {
    PORK_PRE(s.size() >= 54);
    return s[54];
}

// Not satisfiable in model B either: they contradict each other.
// rules: SLV-20, SLV-130
// expect: stone: not silver: preconditions can never hold
int at_least_54_contradiction(const std::vector<int>& s) {
    PORK_PRE(s.size() >= 54 && s.size() < 10);
    return s[0];
}

// A copy does not fit model B: the reason names the bound.
// rules: SLV-20, SLV-130
// expect: stone: not silver: preconditions cannot hold within the model's bounds (--vector-bound 16)
int at_least_54_copy(std::vector<int> s) {
    PORK_PRE(s.size() >= 54);
    s.push_back(1);
    return s[53];
}

// A std::span<const int> read in place has model B too: the precondition
// holds there, and so does the proof.
// rules: SLV-20, SLV-130
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
int at_least_54_span(std::span<const int> s) {
    PORK_PRE(s.size() >= 54);
    return s[53];
}

}  // namespace anysize
