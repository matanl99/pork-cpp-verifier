// pork-args: --silver
// std-trust: builtin
#include <pork/annotations.hpp>
#include <algorithm>
#include <span>

// The forwarding reference binds to a non-const span object.
// rules: STN-156, SLV-17, SLV-48
// expect: silver: assuming
int ranges_lookup(std::span<const int> v, std::span<const int> table) {
  PORK_PRE(v.size() <= 8 && table.size() == 16);
  PORK_PRE(std::ranges::all_of(v, [](int x) { return x >= 0 && x < 16; }));
  return v.empty() ? 0 : table[static_cast<unsigned>(v[0])];
}

// rules: STN-156, SLV-48
// expect: silver
static bool negative(int x) { return x < 0; }

// rules: STN-156, SLV-17, SLV-48
// expect: silver: assuming
int nonnegative(std::span<const int, 2> s) {
  PORK_PRE(std::ranges::none_of(s, negative));
  return s[0] < 0 ? s[2] : s[0];
}

// rules: STN-156, SLV-17, SLV-48
// expect: stone: not silver (error): precondition of 'std::span::operator[]'
int some_negative(std::span<const int, 2> s) {
  PORK_PRE(std::ranges::any_of(s, negative));
  return s[0] < 0 ? s[2] : s[0];
}

// A read-only projection of each element is allowed too.
// rules: STN-156, SLV-17, SLV-48
// expect: silver: assuming
int projected(std::span<const int, 2> s) {
  PORK_PRE(std::ranges::all_of(s, negative, [](int x) { return x; }));
  return s[1] < 0 ? s[0] : s[2];
}

// A writable predicate must not get the read exemption.
// rules: STN-156, STN-189
// expect: not-stone: which may change the elements it is given
void writing_predicate(std::span<int> v) {
  PORK_PRE(std::ranges::all_of(v, [](int& x) { x = 1; return true; }));
}

// Captures are checked separately from the range.
// rules: STN-154, STN-156
// expect: not-stone: lambda argument writes 'count', captured by reference
void writing_capture(std::span<const int> v, int& count) {
  PORK_PRE(std::ranges::all_of(v, [&](int x) { ++count; return x != 0; }));
}
