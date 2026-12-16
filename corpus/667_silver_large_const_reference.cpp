// pork-args: --silver --silver-jobs=1
//
// SLV-59: a `const T&` to an object of at least 1024 bytes is a pointer in C,
// as T& is, and so is *this in a const method of such a class, so a step
// that reads one element of a 64 KiB std::array does not copy the array in
// its proof. The step is proved through the pointer, and an induction loop
// over the array (SLV-125) with it. With esbmc the object stays a copy.

// std-trust: builtin
#include <array>
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>

namespace large_const {

using Samples = std::array<std::uint8_t, 65536>;

struct Sum {
    std::uint64_t total;
};

// rules: SLV-59
// expect: silver: assuming
bool add_at(const Samples& in, std::size_t k, Sum& s) {
    PORK_PRE(k < in.size() && s.total <= (k << 8));
    PORK_POST(bool, s.total <= ((k + 1) << 8));
    s.total += in[k];
    return true;
}

// rules: SLV-59, SLV-125
// expect: silver: assuming
std::uint64_t total(const Samples& in) {
    Sum s{0};
    for (std::size_t k = 0; k < in.size(); ++k)
        if (!add_at(in, k, s)) break;
    return s.total;
}

class Recording {
  public:
    // *this is a pointer in the const method.
    // rules: SLV-59
    // expect: silver: assuming
    std::uint8_t at(std::size_t k) const {
        PORK_PRE(k < kSize);
        PORK_POST(std::uint8_t, true);
        return samples_[k];
    }

    static constexpr std::size_t kSize = 65536;

  private:
    Samples samples_{};
};

// The harness makes an input of at least 1024 bytes a static that is
// assigned its value: as a local initialized from the call, a step reading
// one element of a 1 MiB array ran out of memory.
using Archive = std::array<std::uint8_t, std::size_t{1} << 20>;

// rules: SLV-59
// expect: silver: assuming
std::uint8_t byte_at(const Archive& a, std::size_t k) {
    PORK_PRE(k < a.size());
    PORK_POST(std::uint8_t, true);
    return a[k];
}

}  // namespace large_const
