// pork-args: --silver
//
// SLV-189: the size bound of a precondition is looked for among the
// conjuncts of every PORK_PRE. A conjunct whose operand is a call of a
// conversion operator (here 'w < 5', through operator int) is not a size
// call. A pork built with assertions once stopped there, so this case
// keeps the search to names of plain identifiers.

// std-trust: builtin
#include <pork/annotations.hpp>
#include <span>

struct W {
  int v;
  // rules: SLV-189
  // expect: silver
  operator int() const { return v; }
};

// rules: SLV-189
// expect: silver: assuming type std::span
int bounded_sum(std::span<const int> r, W w) {
  PORK_PRE(w < 5);
  PORK_PRE(r.size() < 4);
  int s = 0;
  for (int x : r) s += x % 8;
  return s;
}
