// pork-args: --silver --unwind=3
//
// SLV-125 over fields: the loop's data may be a field of *this or of a
// parameter (`pixels_`, `f.pixels`), and the step a method called on *this
// (`halve_at(k)`). A step that is not const writes all of *this: every
// round after a jump starts from any object where the step's precondition
// holds. The arrays have 4096 elements, far more rounds than --unwind.

// std-trust: builtin
#include <array>
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>

namespace members {

constexpr std::size_t kSize = 4096;
using Plane = std::array<std::uint8_t, kSize>;

// rules: SLV-17
// expect: silver: assuming std::array
void invert_at(Plane& p, std::size_t k) {
    PORK_PRE(k < p.size());
    PORK_POST(void, true);
    p[k] = static_cast<std::uint8_t>(255 - p[k]);
}

struct Total {
    std::uint64_t sum;
};

// rules: SLV-17
// expect: silver: assuming std::array
bool add_at(const Plane& p, std::size_t k, Total& t) {
    PORK_PRE(k < p.size() && t.sum <= (k << 8));
    PORK_POST(bool, t.sum <= ((k + 1) << 8));
    t.sum += p[k];
    return true;
}

class Frame {
public:
    // A field of *this as data, a free step.
    // rules: SLV-125
    // expect: silver: assuming std::array
    void invert() {
        for (std::size_t k = 0; k < pixels_.size(); ++k) invert_at(pixels_, k);
    }

    // rules: SLV-125
    // expect: silver: assuming std::array
    std::uint64_t brightness() const {
        Total t{0};
        for (std::size_t k = 0; k < pixels_.size(); ++k)
            if (!add_at(pixels_, k, t)) break;
        return t.sum;
    }

    // rules: SLV-17
    // expect: silver: assuming std::array
    void halve_at(std::size_t k) {
        PORK_PRE(k < kSize);
        PORK_POST(void, true);
        pixels_[k] = static_cast<std::uint8_t>(pixels_[k] / 2u);
    }

    // The step is a method on *this.
    // rules: SLV-125
    // expect: silver: assuming std::array
    void halve() {
        for (std::size_t k = 0; k < pixels_.size(); ++k) halve_at(k);
    }

    // rules: SLV-17
    // expect: silver: assuming
    void count_at(std::size_t k) {
        PORK_PRE(k < kSize && seen_ < kSize);
        PORK_POST(void, true);
        ++seen_;
    }

    // The step's contract does not say how seen_ changes, so after a round
    // seen_ is any value: the next round's precondition is not proved. The
    // round after a jump starts from any object where the precondition
    // holds, not from the object at the start of the loop. Three unrolled
    // rounds suffice to confirm the contract failure without copying
    // the 4096-element plane through 64 calls.
    // rules: SLV-125
    // expect: stone: not silver (error): precondition of 'members::Frame::count_at'
    void count_all() {
        PORK_PRE(seen_ == 0);
        for (std::size_t k = 0; k < kSize; ++k) count_at(k);
    }

private:
    Plane pixels_{};
    std::size_t seen_ = 0;
};

struct Pair {
    Plane left;
    Plane right;
};

// A field of a parameter as data.
// rules: SLV-125
// expect: silver: assuming std::array
void invert_left(Pair& p) {
    for (std::size_t k = 0; k < p.left.size(); ++k) invert_at(p.left, k);
}

}  // namespace members
