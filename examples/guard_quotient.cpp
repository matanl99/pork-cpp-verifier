#include <pork/annotations.hpp>

#include <cstdint>

// The promise follows from part <= whole, but only through a fact about a
// product and a quotient. Silver gave no answer for this form.
std::uint32_t share_proved(std::uint16_t amount, std::uint16_t part, std::uint16_t whole) {
  PORK_PRE(whole > 0 && part <= whole);
  PORK_POST(std::uint32_t r, r <= amount);
  return static_cast<std::uint32_t>(amount) * part / whole;
}

// The same value with a guard that never fires: the promise follows from
// one comparison.
std::uint32_t share_guard(std::uint16_t amount, std::uint16_t part, std::uint16_t whole) {
  PORK_PRE(whole > 0 && part <= whole);
  PORK_POST(std::uint32_t r, r <= amount);
  const std::uint32_t q = static_cast<std::uint32_t>(amount) * part / whole;
  return q <= amount ? q : amount;
}
