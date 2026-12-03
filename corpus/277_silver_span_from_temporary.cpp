// SLV-83: std::span<const T> ur en temporär std::vector vid ett anrop
// (`write(bytes(r))`): spannet pekar in i temporären, som lever till satsens
// slut. I C en sammansatt literal, som lever till blockets slut.
// pork-args: --silver
#include <cstdint>
#include <pork/annotations.hpp>
#include <span>
#include <vector>

// rules: SLV-83
// expect: silver: assuming
std::vector<std::uint8_t> bytes(std::uint8_t r) {
  std::vector<std::uint8_t> v;
  v.push_back(0x48);
  v.push_back(r);
  return v;
}

// rules: SLV-83
// expect: silver: assuming
int checksum(std::span<const std::uint8_t> s) {
  int n = 0;
  for (std::uint8_t b : s) n += b;
  return n;
}

// rules: SLV-83
// expect: silver: assuming
int second(std::span<const std::uint8_t> s) {
  PORK_PRE(s.size() >= 2);
  return s[1];
}

// rules: SLV-83
// expect: silver: assuming
int encode(std::uint8_t r) { return checksum(bytes(r)); }

// Förvillkoret i `second` bevisas mot temporärens storlek.
// rules: SLV-83
// expect: silver: assuming
int encode_second(std::uint8_t r) { return second(bytes(r)) + checksum(bytes(r)); }

// En tom temporär: förvillkoret håller inte.
// rules: SLV-83
// expect: stone: not silver: precondition of 'second'
int empty_second() { return second(std::vector<std::uint8_t>{}); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"bytes", [] { return bytes(1).size() == 2 ? 0 : 1; }},
               {"checksum", [] { std::vector<std::uint8_t> v{1, 2}; return checksum(v) == 3 ? 0 : 1; }},
               {"encode", [] { return encode(2) == 0x48 + 2 ? 0 : 1; }},
               {"encode_second", [] { return encode_second(2) == 2 + 0x48 + 2 ? 0 : 1; }})
#endif
