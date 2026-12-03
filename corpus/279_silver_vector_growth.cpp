// pork-args: --silver
//
// SLV-85: indata har högst N element (--vector-bound, antagandet), modellen
// har plats för N + G (--vector-growth, förvalt 8). En funktion som lägger
// till högst G element till indata bevisas; fler är ett fynd.
#include <cstdint>
#include <string>
#include <vector>

// rules: SLV-85
// expect: silver: assuming std::vector size <= 16
void append32(std::vector<std::uint8_t>& bytes, std::int32_t v) {
  auto u = static_cast<std::uint32_t>(v);
  bytes.push_back(static_cast<std::uint8_t>(u));
  bytes.push_back(static_cast<std::uint8_t>(u >> 8));
  bytes.push_back(static_cast<std::uint8_t>(u >> 16));
  bytes.push_back(static_cast<std::uint8_t>(u >> 24));
}

// rules: SLV-85
// expect: silver: assuming std::vector size <= 16
void append64(std::vector<std::uint8_t>& bytes, std::uint64_t u) {
  for (int i = 0; i < 8; ++i) bytes.push_back(static_cast<std::uint8_t>(u >> (8 * i)));
}

// rules: SLV-85
// expect: silver: assuming
void suffix(std::string& s) { s += ".o"; }

// Nio element till: en mer än G.
// rules: SLV-85
// expect: stone: not silver: std::vector may grow beyond 24 elements (raise --vector-growth)
void append72(std::vector<std::uint8_t>& bytes, std::uint64_t u) {
  append64(bytes, u);
  bytes.push_back(0);
}

// Två indata: resultatet kan få 2N element.
// rules: SLV-85
// expect: stone: not silver: std::vector may grow beyond 24 elements
void concat(std::vector<int>& a, const std::vector<int>& b) {
  for (int x : b) a.push_back(x);
}

// Det som tillkommer räknas med i samma funktion: storleken efter är n + 4.
// rules: SLV-85
// expect: silver: assuming
int grown_size(std::vector<std::uint8_t> bytes) {
  std::size_t n = bytes.size();
  append32(bytes, 7);
  int z = 0;
  // analyzer: core.DivideZero: CSA modellerar inte behållaren; Silver bevisar att grenen inte nås
  return bytes.size() == n + 4 && bytes.back() == 0 ? 1 : 10 / z;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"append32", [] { std::vector<std::uint8_t> v; append32(v, 1); return v.size() == 4 ? 0 : 1; }},
    {"append64", [] { std::vector<std::uint8_t> v; append64(v, 1); return v.size() == 8 ? 0 : 1; }},
    {"suffix", [] { std::string s = "a"; suffix(s); return s == "a.o" ? 0 : 1; }},
    {"append72", [] { std::vector<std::uint8_t> v; append72(v, 1); return v.size() == 9 ? 0 : 1; }},
    {"concat", [] { std::vector<int> a{1}; concat(a, {2}); return a.size() == 2 ? 0 : 1; }},
    {"grown_size", [] { return grown_size({1, 2}) == 1 ? 0 : 1; }})
#endif
