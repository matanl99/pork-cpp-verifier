// pork-args: --silver
// std-trust: builtin
//
// SLV-145: the findings belong to the reason. When another reason takes
// the place of the proof's (a comparator that is no strict weak order),
// the findings of that proof are not listed, in the report or in
// --verdicts-out; and a function whose flow requirements hold keeps its
// findings at Bronze.

#include <algorithm>
#include <pork/annotations.hpp>
#include <vector>

// rules: SLV-145
// expect: silver
bool clearly_less(int a, int b) { return a / 2 < b / 2 - 2; }

// The division is a finding of the proof, but the comparator is the reason.
// rules: SLV-145
// expect: stone: not silver (error): the comparator 'clearly_less' is not shown to be a strict weak order: strict weak order of 'clearly_less' ([alg.sorting]): incomparability is transitive
int unused(int x, std::vector<int>& v) {
  if constexpr (false) std::sort(v.begin(), v.end(), clearly_less);
  return 1 / x;
}

// rules: SLV-145
// expect: bronze: not silver (error): division by zero in 10 / x at 969_silver_findings_of_the_reason.cpp:31
// expect[esbmc]: bronze: not silver (error): division by zero at 969_silver_findings_of_the_reason.cpp:31 (with PORK_PRE(x != 0) the proof holds)
void scaled(int x, int& y) {
  PORK_DEPENDS(y, x);
  y = 10 / x;
}
