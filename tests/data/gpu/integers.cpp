#include <pork/annotations.hpp>
#include <cstdint>

std::uint32_t offset(std::uint32_t n) {
  PORK_POST(std::uint32_t r, r >= n);
  return n + 1024u;
}

int product(std::uint16_t x, std::uint16_t y) {
  return int(x) * int(y);
}

int denominator(std::uint16_t x, std::uint16_t y) {
  return 100 / (int(x) - int(y));
}

int index_check(std::uint16_t x, std::uint16_t y) {
  int table[256]{};
  return table[(x + 3u * y) % 257u];
}

std::uint16_t midpoint(std::uint16_t x, std::uint16_t y) {
  PORK_PRE(x <= y);
  PORK_POST(std::uint16_t r, x <= r && r <= y);
  return static_cast<std::uint16_t>(x + y) / 2;
}
