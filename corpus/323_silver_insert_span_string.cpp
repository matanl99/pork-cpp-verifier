// pork-args: --silver
// SLV-84 med en span som källa (P-27) och från en std::string till en
// vektor av std::uint8_t (P-28), testsamlingen 2026-12-04.
#include <cstdint>
#include <pork/annotations.hpp>
#include <span>
#include <string>
#include <vector>

// rules: SLV-84
// expect: silver: assuming
int from_span(std::vector<std::uint8_t>& out, std::span<const std::uint8_t> b) {
  PORK_PRE(out.empty());
  out.insert(out.end(), b.begin(), b.end());
  return out.empty() ? -1 : out[0];
}
// rules: SLV-84
// expect: stone: not silver: precondition of 'std::vector::operator[]': index < size()
int from_span_bad(std::vector<std::uint8_t>& out, std::span<const std::uint8_t> b) {
  PORK_PRE(out.empty());
  out.insert(out.end(), b.begin(), b.end());
  return out[0];
}
// rules: SLV-84
// expect: silver: assuming
int from_string(std::vector<std::uint8_t>& out, const std::string& s) {
  PORK_PRE(out.empty());
  out.insert(out.end(), s.begin(), s.end());
  return out.size() == s.size() ? 0 : 1;
}
