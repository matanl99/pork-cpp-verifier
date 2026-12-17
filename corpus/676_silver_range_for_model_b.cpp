// pork-args: --silver
//
// SLV-130 with a range-for: a range-for over a std::vector or std::deque
// that fits model B (a reference parameter, or a field of *this) goes by
// index up to the size, as v[k] does, so the function is proved for any
// size when its loop is an induction loop (SLV-125) or a search loop
// (SLV-127).

// std-trust: builtin
#include <cstddef>
#include <cstdint>
#include <deque>
#include <pork/annotations.hpp>
#include <vector>

namespace range_b {

// rules: SLV-17
// expect: silver
std::uint8_t mix(std::uint8_t h, std::uint8_t b) {
    PORK_POST(std::uint8_t r, true);
    return static_cast<std::uint8_t>((h << 1) ^ b);
}

// rules: SLV-125, SLV-130
// expect: silver: assuming std::vector size <= PTRDIFF_MAX
std::uint8_t checksum(const std::vector<std::uint8_t>& v) {
    std::uint8_t h = 0;
    for (std::uint8_t b : v) h = mix(h, b);
    return h;
}

// rules: SLV-125, SLV-130
// expect: silver: assuming std::deque size <= PTRDIFF_MAX
std::uint8_t checksum_queue(const std::deque<std::uint8_t>& q) {
    std::uint8_t h = 0;
    for (const std::uint8_t& b : q) h = mix(h, b);
    return h;
}

class Buffer {
public:
    // rules: SLV-125, SLV-130
    // expect: silver: assuming std::vector size <= PTRDIFF_MAX
    std::uint8_t checksum() const {
        std::uint8_t h = 0;
        for (std::uint8_t b : bytes_) h = mix(h, b);
        return h;
    }

private:
    std::vector<std::uint8_t> bytes_;
};

// A step that writes *this may write the range: no induction, the loop is
// unrolled, model A.
class Hasher {
public:
    // rules: SLV-125, SLV-130
    // expect: silver: assuming std::vector size <= 16,
    void absorb_all() {
        for (std::uint8_t b : bytes_) absorb(b);
    }

private:
    // rules: SLV-17
    // expect: silver: assuming std::vector size <= PTRDIFF_MAX
    void absorb(std::uint8_t b) {
        PORK_POST(void, true);
        h_ = mix(h_, b);
    }
    std::vector<std::uint8_t> bytes_;
    std::uint8_t h_ = 0;
};

// A search loop (SLV-127).
// rules: SLV-127, SLV-130
// expect: silver: assuming std::vector size <= PTRDIFF_MAX
bool has_zero(const std::vector<std::uint8_t>& v) {
    for (std::uint8_t b : v)
        if (b == 0) return true;
    return false;
}

// Neither: in model B the loop runs to the true size and stops at the
// prover's loop bound, a finding of the model; model A's verdict stays.
// rules: SLV-130
// expect: silver: assuming std::vector size <= 16,
std::uint64_t sum(const std::vector<std::uint8_t>& v) {
    std::uint64_t s = 0;
    for (std::uint8_t b : v) s += b;
    return s;
}

// rules: SLV-17
// expect: silver
std::uint8_t mix_low(std::uint8_t h, std::uint8_t b) {
    PORK_PRE(h < 128);
    PORK_POST(std::uint8_t r, true);
    return static_cast<std::uint8_t>(h ^ b);
}

// The postcondition does not keep h < 128.
// rules: SLV-125
// expect: stone: not silver (error): precondition of 'range_b::mix_low'
std::uint8_t checksum_low(const std::vector<std::uint8_t>& v) {
    std::uint8_t h = 0;
    for (std::uint8_t b : v) h = mix_low(h, b);
    return h;
}

}  // namespace range_b
