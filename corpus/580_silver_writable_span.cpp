// pork-args: --silver
//
// SLV-129: a std::span<T> (elements that may be written) in Silver. It is
// {size, data} like a std::span<const T>, and a write through it is a write
// to what it points at. A function that gets one may have written its
// elements: its contract gives them new values. As the part of an induction
// loop it writes the elements of the loop's span, and a span that the
// function uses only through size() and such parts has any size.

// std-trust: builtin
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>
#include <span>
#include <vector>

namespace wspan {

// A step that writes a part of fixed size: exactly four elements.
// rules: SLV-67, SLV-129
// expect: silver: assuming type std::span
std::uint32_t put_word(std::span<std::uint8_t, 4> dst, std::uint32_t word) {
    PORK_PRE(true);
    PORK_POST(std::uint32_t r, r < 251u);
    dst[0] = static_cast<std::uint8_t>(word & 0xffu);
    dst[1] = static_cast<std::uint8_t>((word >> 8) & 0xffu);
    dst[2] = static_cast<std::uint8_t>((word >> 16) & 0xffu);
    dst[3] = static_cast<std::uint8_t>(word >> 24);
    return (word * 7u + 3u) % 251u;
}

// The loop writes the span part by part: any size.
// rules: SLV-125, SLV-129
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
std::uint32_t pack_all(std::span<std::uint8_t> out) {
    std::uint32_t word = 11;
    for (std::size_t at = 0; at + 4 <= out.size(); at += 4) {
        word = put_word(out.subspan(at).first<4>(), word);
    }
    return word;
}

// The last part may run past the end.
// rules: SLV-15, SLV-129
// expect: stone: not silver: precondition of 'std::span::first': count <= size()
std::uint32_t pack_one_too_far(std::span<std::uint8_t> out) {
    std::uint32_t word = 11;
    for (std::size_t at = 0; at + 3 <= out.size(); at += 4) {
        word = put_word(out.subspan(at).first<4>(), word);
    }
    return word;
}

// The function reads out[0] too, so the span is bounded; a round starts
// after earlier rounds wrote parts of it, so out[0] may be 0 after the loop.
// rules: SLV-125, SLV-129
// expect: stone: not silver: division by zero
int pack_then_divide(std::span<std::uint8_t> out) {
    PORK_PRE(out.size() >= 8 && out[0] == 1);
    std::uint32_t word = 0;
    for (std::size_t at = 0; at + 4 <= out.size(); at += 4) {
        word = put_word(out.subspan(at).first<4>(), word);
    }
    return 10 / out[0];
}

// A part of a vector: the write reaches the vector.
// rules: SLV-129
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
void put_at(std::vector<std::uint8_t>& bytes, std::size_t pos, std::uint32_t word) {
    if (pos <= bytes.size() && bytes.size() - pos >= 4) {
        put_word(std::span(bytes).subspan(pos).first<4>(), word);
    }
}

// put_word writes 1 at pos, but its contract says nothing about the bytes:
// after the call bytes[pos] is any value, so this may divide by zero.
// rules: SLV-129
// expect: stone: not silver: division by zero
int put_then_divide(std::vector<std::uint8_t>& bytes, std::size_t pos) {
    if (pos > bytes.size() || bytes.size() - pos < 4 || bytes[pos] == 0) {
        return 0;
    }
    put_word(std::span(bytes).subspan(pos).first<4>(), 1);
    return 10 / bytes[pos];
}

// Without a contract the call is inlined: the write itself is seen.
// rules: SLV-129
// expect: silver: assuming type std::span
void clear_first(std::span<std::uint8_t, 4> dst) {
    dst[0] = 0;
}

// rules: SLV-129
// expect: stone: not silver: division by zero
int clear_then_divide(std::vector<std::uint8_t>& bytes) {
    if (bytes.size() < 4) {
        return 0;
    }
    clear_first(std::span(bytes).first<4>());
    return 10 / bytes[0];
}

// A dynamic span<T> as a span<const T>.
// rules: SLV-26
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
std::uint32_t sum_of(std::span<const std::uint8_t> data) {
    std::uint32_t sum = 0;
    for (std::uint8_t b : data) {
        sum += b;
    }
    return sum;
}

// rules: SLV-129
// expect: silver: assuming std::span size <= 16
std::uint32_t mark_then_sum(std::span<std::uint8_t> data) {
    if (!data.empty()) {
        data[0] = 5;
    }
    return sum_of(data);
}

// A dispatching call with a span<T> parameter: not translated yet.
struct ISink {
    virtual ~ISink() = default;
    // rules: SLV-2
    // expect: silver: assuming type std::span
    virtual void fill(std::span<std::uint8_t, 4> dst) { dst[0] = 0; }
};

// rules: SLV-129
// expect: stone: not silver: cannot translate to C: dispatching call with a std::span<T> parameter (not translated yet)
void fill_through(ISink& sink, std::span<std::uint8_t, 4> dst) {
    sink.fill(dst);
}

}  // namespace wspan
