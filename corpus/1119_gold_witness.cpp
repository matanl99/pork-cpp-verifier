// GLD-1, GLD-2, GLD-3: under --gold a Silver function with PORK_POST is
// Gold when an otherwise valid result breaks the postcondition; one whose
// postcondition every result meets stays Silver with the reason; one
// without PORK_POST, or with only PORK_UNCHANGED, stays Silver.
// pork-args: --gold
#include <pork/annotations.hpp>

// rules: GLD-1, GLD-2
// expect: gold
int larger(int a, int b) {
  PORK_POST(int r, r >= a && r >= b);
  PORK_POST(int r, r == a || r == b);
  return a > b ? a : b;
}

// rules: GLD-1, GLD-3
// expect: silver: not gold: POST excludes no output in the model
int any_result(int x) {
  PORK_POST(int r, r == r);
  return x;
}

// rules: GLD-1
// expect: silver
int halve(int x) { return x / 2; }

// rules: GLD-1
// expect: silver
void keep(int& x) {
  PORK_UNCHANGED(x);
}
