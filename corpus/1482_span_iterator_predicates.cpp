// pork-args: --silver
// std-trust: builtin
#include <pork/annotations.hpp>
#include <algorithm>
#include <array>
#include <cassert>
#include <span>

using Table = std::array<int, 16>;

// rules: SLV-48
// expect: silver
static bool small(int x) { return x >= 0 && x < 16; }

// rules: SLV-17, SLV-48, SLV-67
// expect: silver: assuming
int fixed_lookup(std::span<const int, 16> a, const Table& table) {
  PORK_PRE(std::all_of(a.begin(), a.end(), small));
  return table[static_cast<unsigned>(a[2])];
}

// rules: SLV-17, SLV-48
// expect: silver: assuming
int dynamic_lookup(std::span<const int> a, const Table& table) {
  PORK_PRE(a.size() >= 3 && a.size() <= 8);
  PORK_PRE(std::all_of(a.begin(), a.end(), small));
  return table[static_cast<unsigned>(a[2])];
}

// The last element matters, even when the previous elements pass.
// rules: SLV-48
// expect: stone: not silver (error): assertion 'ok'
void last_fails(std::span<const int> a) {
  PORK_PRE(a.size() == 3 && a[0] == 1 && a[1] == 2 && a[2] == 16);
  bool ok = std::all_of(a.begin(), a.end(), small);
  assert(ok);
}

// rules: SLV-48
// expect: silver: assuming
void empty_or_singleton(std::span<const int> s) {
  PORK_PRE(s.size() <= 1);
  bool all = std::all_of(s.begin(), s.end(), small);
  bool any = std::any_of(s.begin(), s.end(), small);
  bool none = std::none_of(s.begin(), s.end(), small);
  assert(s.empty() ? (all && !any && none) : (all == any && none != any));
}

// rules: SLV-48, SLV-67
// expect: silver: assuming
void any_two(std::span<const int, 2> s) {
  bool any = std::any_of(s.begin(), s.end(), [](int x) { return x == 2; });
  assert(any == (s[0] == 2 || s[1] == 2));
}

// rules: SLV-48, SLV-67
// expect: silver: assuming
void none_two(std::span<const int, 2> s) {
  bool none = std::none_of(s.begin(), s.end(), small);
  assert(none == (!small(s[0]) && !small(s[1])));
}

// A pair from different spans must not become a whole span.
// rules: SLV-48
// expect: not-stone: not known to be the same object
bool mixed(std::span<const int> a, std::span<const int> b) {
  return std::all_of(a.begin(), b.end(), small);
}
