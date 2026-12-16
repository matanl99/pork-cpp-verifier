// pork-args: --silver
//
// SLV-68, SLV-130: a std::vector of bytes made a writable std::span at a
// call to a function with PORK_POST takes the contract, and the elements get
// new values for any size (model B), as for a span that is only read. The
// function that writes is proved for every size too. ESBMC copies the new
// bytes in a loop, which stops at --unwind, and keeps the vector's bound.

// std-trust: builtin
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>
#include <span>
#include <vector>

namespace vector_span {

constexpr std::size_t kMax = std::size_t{1} << 24;

// rules: SLV-17
// expect: silver: assuming
bool clear_block(std::size_t k, std::span<std::uint8_t, 8> part) {
    PORK_PRE(k <= kMax);
    PORK_POST(bool, true);
    for (std::uint8_t& b : part) b = 0;
    return true;
}

// rules: SLV-125, SLV-129
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
void clear_all(std::span<std::uint8_t> bytes) {
    PORK_PRE(bytes.size() <= kMax);
    PORK_POST(void, true);
    for (std::size_t k = 0; k + 8 <= bytes.size(); k += 8)
        if (!clear_block(k, bytes.subspan(k).first<8>())) break;
}

// The vector through the span: any size.
// rules: SLV-68, SLV-130
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size, std::vector size <= PTRDIFF_MAX / element size
// expect[esbmc]: silver: assuming std::span size <= PTRDIFF_MAX / element size, std::vector size <= 16
void clear(std::vector<std::uint8_t>& buffer) {
    PORK_PRE(buffer.size() <= kMax);
    clear_all(buffer);
}

// After the call the elements are new values, and the size is the same.
// rules: SLV-68, SLV-130
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size, std::vector size <= PTRDIFF_MAX / element size
// expect[esbmc]: silver: assuming std::span size <= PTRDIFF_MAX / element size, std::vector size <= 16
std::uint8_t clear_then_first(std::vector<std::uint8_t>& buffer) {
    PORK_PRE(buffer.size() <= kMax && !buffer.empty());
    clear_all(buffer);
    return buffer[0];
}

}  // namespace vector_span
