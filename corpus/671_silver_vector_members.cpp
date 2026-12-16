// pork-args: --silver
//
// SLV-130 for fields: a std::vector of integers that is a field of *this or
// of a reference parameter has model B too, when the class holds vectors
// only as fields of their own and the function uses them in place (as for a
// vector parameter). Such a function is proved for every size. A field that
// grows, or a copy of the object, keeps model A's bound.

// std-trust: builtin
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>
#include <span>
#include <vector>

namespace vector_members {

constexpr std::size_t kMax = std::size_t{1} << 24;

// rules: SLV-17
// expect: silver: assuming type std::span
bool invert_block(std::size_t k, std::span<std::uint8_t, 4> px) {
    PORK_PRE(k <= kMax);
    PORK_POST(bool, true);
    for (std::uint8_t& p : px) p = static_cast<std::uint8_t>(255 - p);
    return true;
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
void invert_span(std::span<std::uint8_t> px) {
    PORK_PRE(px.size() <= kMax);
    PORK_POST(void, true);
    for (std::size_t k = 0; k + 4 <= px.size(); k += 4)
        if (!invert_block(k, px.subspan(k).first<4>())) break;
}

class Buffer {
public:
    // (ESBMC writes the span in a loop up to --unwind: model A's bound,
    // where the call is never reached.)
    // rules: SLV-68, SLV-130
    // expect: silver: assuming std::span size <= PTRDIFF_MAX / element size, std::vector size <= PTRDIFF_MAX / element size
    // expect[esbmc]: stone: not silver (model limit): line 46 is never reached
    void invert() {
        if (bytes_.size() > kMax) return;
        invert_span(bytes_);
    }

    // rules: SLV-130
    // expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
    std::uint8_t last() const {
        PORK_PRE(!bytes_.empty());
        return bytes_[bytes_.size() - 1];
    }

    // Wrong for more than 1000 bytes: found only in model B, where the
    // reason ends with "(with a std::vector of any size)".
    // rules: SLV-130
    // expect: stone: not silver (error): precondition of 'std::vector::operator[]'
    std::uint8_t far() const {
        if (bytes_.size() > 1000) return bytes_[2 * bytes_.size()];
        return 0;
    }

    // Grows the vector: model A only.
    // rules: SLV-130
    // expect: silver: assuming std::vector size <= 16,
    void add(std::uint8_t b) {
        if (bytes_.size() < 16) bytes_.push_back(b);
    }

private:
    std::vector<std::uint8_t> bytes_;
    int tag_ = 0;
};

struct Holder {
    std::vector<std::uint8_t> data;
};

// A field of a reference parameter.
// rules: SLV-130
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
std::uint8_t first(const Holder& h) {
    PORK_PRE(!h.data.empty());
    return h.data[0];
}

// A copy of the object: model A only.
// rules: SLV-130
// expect: silver: assuming std::vector size <= 16,
std::uint8_t first_of_copy(const Holder& h) {
    PORK_PRE(!h.data.empty());
    Holder c = h;
    return c.data[0];
}

}  // namespace vector_members
