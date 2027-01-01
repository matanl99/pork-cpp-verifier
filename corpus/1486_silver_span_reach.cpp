// pork-args: --silver
// std-trust: builtin
//
// Reaching the predicates requires two adjacent ints and a small span
// size in the same input. The first element forces a second comparison.

#include <pork/annotations.hpp>

#include <algorithm>
#include <cassert>
#include <span>

// rules: SLV-48, SLV-88
// expect: silver: assuming
void one_match(std::span<const int, 2> s) {
  PORK_PRE(s[0] < 0 && s[1] == 2);
  bool any = std::any_of(s.begin(), s.end(), [](int x) { return x == 2; });
  assert(any);
}

// rules: SLV-48
// expect: silver
static bool small(int x) { return x >= 0 && x < 16; }

// rules: SLV-48, SLV-88
// expect: silver: assuming
void both(std::span<const int, 2> s) {
  PORK_PRE(s[0] < 0 && s[1] == 2);
  bool any = std::any_of(s.begin(), s.end(), [](int x) { return x == 2; });
  bool none = std::none_of(s.begin(), s.end(), small);
  assert(any && !none);
}
