// The adjacent test-only trust file names four library operations.
// A conversion at the call site still needs its own definition.
#include <bit>
#include <cstddef>
#include <utility>
enum class Phase : unsigned { start, finish };

// rules: STN-24
// expect: stone: assuming std::to_integer
unsigned byte_value(std::byte value) { return std::to_integer<unsigned>(value); }
// rules: STN-24
// expect: stone: assuming std::byteswap
unsigned swapped(unsigned word) { return std::byteswap(word); }
// rules: STN-24
// expect: stone: assuming std::in_range
bool fits(int change) { return std::in_range<unsigned>(change); }
// rules: STN-24
// expect: stone: assuming std::to_underlying
unsigned code(Phase phase) { return std::to_underlying(phase); }

struct Input {
  operator std::byte() const;
  operator unsigned() const;
  operator int() const;
  operator Phase() const;
};
// rules: STN-24
// expect: not-stone: Input::operator
unsigned hidden_byte(Input obj) { return std::to_integer<unsigned>(obj); }
// rules: STN-24
// expect: not-stone: Input::operator
unsigned hidden_swap(Input obj) { return std::byteswap<unsigned>(obj); }
// rules: STN-24
// expect: not-stone: Input::operator
bool hidden_range(Input obj) { return std::in_range<unsigned, int>(obj); }
// rules: STN-24
// expect: not-stone: Input::operator
unsigned hidden_code(Input obj) { return std::to_underlying<Phase>(obj); }
