// STN-191: a bound with more positions than Stone keeps (64) may hide a
// reversed one, so the range is rejected (1398 shows it at 64). The hidden
// --range-bound-positions sets the cap lower here, so four arms run past
// it and three do not.
// pork-args: --range-bound-positions=3

#include <algorithm>

// Four forward positions: past the cap of three, so unknown is rejected.
// rules: STN-191
// expect: not-stone: calls std::find with a range whose bounds have more positions than Stone follows
bool four_forward(const int (&a)[8], int c) {
  return std::find(c == 0 ? &a[0] : c == 1 ? &a[1] : c == 2 ? &a[2] : &a[3], &a[5], 1) != &a[5];
}

// Three forward positions: within the cap.
// rules: STN-191
// expect: stone: assuming std::find
bool three_forward(const int (&a)[8], int c) {
  return std::find(c == 0 ? &a[0] : c == 1 ? &a[1] : &a[2], &a[5], 1) != &a[5];
}

// A repeated position is one position: within the cap.
// rules: STN-191
// expect: stone: assuming std::find
bool repeated(const int (&a)[8], int c) {
  return std::find(c == 0 ? &a[0] : c == 1 ? &a[1] : c == 2 ? &a[0] : &a[2], &a[5], 1) != &a[5];
}

// Within the cap a reversed arm is found by name.
// rules: STN-191
// expect: not-stone: may run from element 7 to element 5
bool reversed_within(const int (&a)[8], int c) {
  return std::find(c == 0 ? &a[0] : c == 1 ? &a[1] : &a[7], &a[5], 1) != &a[5];
}
