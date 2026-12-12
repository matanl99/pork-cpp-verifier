// pork-args: --silver
//
// SLV-115: a relational comparison that converts a signed operand to unsigned
// checks that the operand is not negative. Equality and constants that are
// not negative are not checked.

#include <pork/annotations.hpp>
#include <vector>

// rules: SLV-115
// expect: stone: not silver: signed operand of a comparison with unsigned is negative at 552_silver_sign_compare.cpp:13
bool under(unsigned limit, int level) {
  return limit < level;
}

// rules: SLV-115
// expect: stone: not silver: signed operand of a comparison with unsigned is negative at 552_silver_sign_compare.cpp:19
bool in_range(const std::vector<int>& slots, int pos) {
  return pos < slots.size();
}

// rules: SLV-115
// expect: stone: not silver: signed operand of a comparison with unsigned is negative at 552_silver_sign_compare.cpp:25
bool at_least(unsigned long total, long need) {
  return need <= total;
}

// rules: SLV-115
// expect: silver: assuming std::vector size <= 16
bool in_range_checked(const std::vector<int>& slots, int pos) {
  return pos >= 0 && pos < slots.size();
}

// rules: SLV-115, SLV-17
// expect: silver
bool under_known(unsigned limit, int level) {
  PORK_PRE(level >= 0);
  return limit < level;
}

// rules: SLV-115
// expect: silver: assuming std::vector size <= 16
int position(const std::vector<int>& slots, int wanted) {
  for (int k = 0; k < slots.size(); ++k)
    if (slots[k] == wanted) return k;
  return -1;
}

// rules: SLV-115
// expect: silver
bool same(unsigned limit, int level) {
  return limit == level;
}

// rules: SLV-115
// expect: silver
bool small(unsigned limit) {
  return limit < 10;
}

// rules: SLV-115
// expect: silver
bool both_signed(long total, int need) {
  return need < total;
}
