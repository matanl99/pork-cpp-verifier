// STN-191: a bound with more positions than Stone follows (the walk over
// its spellings stops after a budget of nodes) may hide a reversed one, so
// the range is rejected: unknown is rejected. The budget is 4096 nodes; the
// hidden --range-bound-nodes sets it lower here, so twenty arms of a
// conditional run past it and a few do not. Past the budget the range is
// rejected whatever the arms are; within it the arms keep their verdicts.
// pork-args: --range-bound-nodes=32

#include <algorithm>

// The last arm, &a[3], would make [3, 1).
// rules: STN-191
// expect: not-stone: calls std::find with a range whose bounds have more positions than Stone follows
bool past_the_budget(const int (&a)[4], int c, int i) {
  return std::find(c == 0 ? &a[i]
                   : c == 1 ? &a[i]
                   : c == 2 ? &a[i]
                   : c == 3 ? &a[i]
                   : c == 4 ? &a[i]
                   : c == 5 ? &a[i]
                   : c == 6 ? &a[i]
                   : c == 7 ? &a[i]
                   : c == 8 ? &a[i]
                   : c == 9 ? &a[i]
                   : c == 10 ? &a[i]
                   : c == 11 ? &a[i]
                   : c == 12 ? &a[i]
                   : c == 13 ? &a[i]
                   : c == 14 ? &a[i]
                   : c == 15 ? &a[i]
                   : c == 16 ? &a[i]
                   : c == 17 ? &a[i]
                   : c == 18 ? &a[i]
                   : c == 19 ? &a[i]
                   : &a[3],
                   &a[1], 1) != &a[1];
}
// Every arm is forward, but past the budget nothing is known.
// rules: STN-191
// expect: not-stone: calls std::find with a range whose bounds have more positions than Stone follows
bool forward_past_the_budget(const int (&a)[4], int c, int i) {
  return std::find(c == 0 ? &a[i]
                   : c == 1 ? &a[i]
                   : c == 2 ? &a[i]
                   : c == 3 ? &a[i]
                   : c == 4 ? &a[i]
                   : c == 5 ? &a[i]
                   : c == 6 ? &a[i]
                   : c == 7 ? &a[i]
                   : c == 8 ? &a[i]
                   : c == 9 ? &a[i]
                   : c == 10 ? &a[i]
                   : c == 11 ? &a[i]
                   : c == 12 ? &a[i]
                   : c == 13 ? &a[i]
                   : c == 14 ? &a[i]
                   : c == 15 ? &a[i]
                   : c == 16 ? &a[i]
                   : c == 17 ? &a[i]
                   : c == 18 ? &a[i]
                   : c == 19 ? &a[i]
                   : &a[0],
                   &a[1], 1) != &a[1];
}
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' that may run from element 3 to element 1
bool reversed_within_the_budget(const int (&a)[4], int c, int i) {
  return std::find(c == 0 ? &a[i]
                   : c == 1 ? &a[i]
                   : c == 2 ? &a[i]
                   : c == 3 ? &a[i]
                   : c == 4 ? &a[i]
                   : &a[3],
                   &a[1], 1) != &a[1];
}
// rules: STN-191
// expect: stone: assuming
bool forward_within_the_budget(const int (&a)[4], int c, int i) {
  return std::find(c == 0 ? &a[i]
                   : c == 1 ? &a[i]
                   : c == 2 ? &a[i]
                   : c == 3 ? &a[i]
                   : c == 4 ? &a[i]
                   : &a[0],
                   &a[1], 1) != &a[1];
}
