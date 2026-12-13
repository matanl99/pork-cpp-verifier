// pork-args: --silver
//
// The help entries for Silver's reasons (docs/help/HLP-*.md), as in
// 602_help_entries.cpp: the entries' "before" examples, each with the entry
// its verdict names. `(not named)`: the entry quotes the verdict, but the
// reason is one that other cases give too, so the line names no entry.

// std-trust: builtin
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>
#include <span>

// rules: SLV-18
// expect: stone: not silver: postcondition
int clamp(int x) {
  PORK_PRE(x >= 0 && x <= 1000);
  PORK_POST(int r, r >= 0 && r <= 100);
  return x;
}

// help: HLP-RELIES-1
// rules: SLV-18
// expect: stone: not silver: relies on the unproven postcondition of 'clamp'
int percent_of(int x) {
  PORK_PRE(x >= 0 && x <= 1000);
  return 100 / (clamp(x) + 1);
}

constexpr std::size_t kMax = std::size_t{1} << 20;

struct Sum {
  std::uint32_t total;
};

// rules: SLV-67
// expect: silver: assuming
bool add_block(std::size_t k, std::span<const std::uint8_t, 4> block, Sum& s) {
  PORK_PRE(k <= kMax && s.total <= (k << 8));
  PORK_POST(bool, s.total <= ((k + 4) << 8));
  for (std::uint8_t b : block) s.total += b;
  return true;
}

// Without a bound on the size the next round's precondition does not follow.
// help: HLP-LOOPINV-1
// rules: SLV-125
// expect: stone: not silver: loop invariant: the postcondition of 'add_block' keeps its precondition
std::uint32_t total_unbounded(std::span<const std::uint8_t> in) {
  Sum s{0};
  for (std::size_t k = 0; k + 4 <= in.size(); k += 4)
    if (!add_block(k, in.subspan(k).first<4>(), s)) break;
  return s.total;
}

// The invariant does not hold before the first round: a precondition, as
// any call's.
// help: HLP-LOOPINV-1 (not named)
// rules: SLV-125
// expect: stone: not silver: precondition of 'add_block'
std::uint32_t total_from_one(std::span<const std::uint8_t> in) {
  PORK_PRE(in.size() <= kMax);
  Sum s{1};
  for (std::size_t k = 0; k + 4 <= in.size(); k += 4)
    if (!add_block(k, in.subspan(k).first<4>(), s)) break;
  return s.total;
}
