// pork-args: --silver
//
// SLV-136: a part `a + c <= b` of a PORK_PRE on unsigned values also holds
// when a + c wraps around. When a proof fails and the form that does not
// wrap, `a <= b && b - a >= c`, makes it hold, the reason names that form.
// Only a tip: the verdict stays stone.

// std-trust: builtin
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>
#include <span>
#include <vector>

namespace wraps {

// rules: SLV-136
// expect: stone: (with PORK_PRE(k <= v.size() && v.size() - k >= 4) in place of k + 4 <= v.size(), which wraps around, the proof holds)
std::uint32_t word_at(const std::vector<std::uint8_t>& v, std::size_t k) {
  PORK_PRE(k + 4 <= v.size());
  return v[k] | (std::uint32_t{v[k + 3]} << 24);
}

// rules: SLV-136
// expect: silver: assuming
std::uint32_t word_at_fixed(const std::vector<std::uint8_t>& v, std::size_t k) {
  PORK_PRE(k <= v.size() && v.size() - k >= 4);
  return v[k] | (std::uint32_t{v[k + 3]} << 24);
}

// The other forms: < and the bound first.
// rules: SLV-136
// expect: stone: not silver: precondition of 'std::span::operator[]': index < size() at 604_silver_wrapping_preconditions.cpp:36 (+1 more) (with PORK_PRE(off < s.size() && s.size() - off > 1) in place of s.size() > off + 1, which wraps around, the proof holds)
int second(std::span<const int> s, std::size_t off) {
  PORK_PRE(s.size() > off + 1);
  return s[off] + 0 * s[off + 1];
}

// Two parts at once.
// rules: SLV-136
// expect: stone: (with PORK_PRE(a <= s.size() && s.size() - a >= 1 && b <= s.size() && s.size() - b >= 1) in place of a + 1 <= s.size() && b + 1 <= s.size(), which wraps around, the proof holds)
bool same(std::span<const int> s, std::size_t a, std::size_t b) {
  PORK_PRE(a + 1 <= s.size() && b + 1 <= s.size());
  return s[a] == s[b];
}

// The form that does not wrap still fails: the finding is another, and
// there is no tip.
// rules: SLV-136
// expect: stone: not silver: precondition of 'std::span::operator[]': index < size() at 604_silver_wrapping_preconditions.cpp:53; assuming
int past_end(std::span<const int> s, std::size_t k) {
  PORK_PRE(k + 4 <= s.size());
  return s[k + 4];
}

// k + 1 wrapping to 0 gives s[0], which the bound allows: no finding.
// rules: SLV-136
// expect: silver: assuming
int after(std::span<const int> s, std::size_t k) {
  PORK_PRE(s.size() > k + 1);
  return s[k + 1];
}

}  // namespace wraps
