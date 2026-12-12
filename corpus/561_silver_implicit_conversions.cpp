// pork-args: --silver
//
// SLV-121: an implicit integer conversion that may lose the value is a
// finding in every Silver run; an explicit one only with --silver-strict
// (SLV-30). Constants and conversions between byte types are not checked.

// std-trust: builtin
#include <cstdint>
#include <utility>

// rules: SLV-121
// expect: silver
int halve(int x) { return x / 2; }

// rules: SLV-121
// expect: stone: not silver: integer conversion out of range at 561_silver_implicit_conversions.cpp:18
int count_of(long total) {
  return total;
}

// rules: SLV-121
// expect: stone: not silver: integer conversion out of range at 561_silver_implicit_conversions.cpp:24
unsigned as_size(int n) {
  return n;
}

// rules: SLV-121
// expect: stone: not silver: integer conversion out of range at 561_silver_implicit_conversions.cpp:30
int half_of(long total) {
  return halve(total);
}

// rules: SLV-121
// expect: stone: not silver: integer conversion out of range at 561_silver_implicit_conversions.cpp:36
void store(short& slot, int level) {
  slot = level;
}

// rules: SLV-121, SLV-71
// expect: stone: not silver: integer conversion out of range at 561_silver_implicit_conversions.cpp:42
short first_of(int a) {
  std::pair<short, short> range(a, 0);
  return range.first;
}

// rules: SLV-121
// expect: stone: not silver: integer conversion out of range at 561_silver_implicit_conversions.cpp:49
char byte_of(int code) {
  char c = code;
  return c;
}

// rules: SLV-121
// expect: silver
int count_checked(long total) {
  if (total < 0 || total > 1000) return 0;
  return total;
}

// rules: SLV-121
// expect: silver
int count_cast(long total) {
  return static_cast<int>(total);
}

// rules: SLV-121
// expect: silver
std::uint8_t low_byte(std::uint32_t word) {
  return static_cast<std::uint8_t>(word >> 8);
}

// rules: SLV-121
// expect: silver
unsigned all_bits() {
  unsigned all = -1;
  return all;
}

// rules: SLV-121
// expect: silver
long widened(int n) {
  return n;
}

// rules: SLV-121
// expect: silver
char from_unsigned_byte(unsigned char u) {
  char c = u;
  return c;
}

// rules: SLV-121
// expect: silver
char byte_of_code(int code) {
  if (code < 0 || code > 255) return 0;
  char c = code;
  return c;
}

// rules: SLV-121
// expect: silver
char next(char c) {
  c++;
  return c;
}
