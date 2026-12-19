// pork-args: --silver
// std-trust: builtin
//
// SLV-52: a predicate that an empty range never calls. Its statements are
// not reached in the proof; a lambda that captures nothing and takes
// scalars is then proved on its own for every argument, and reached there.

#include <algorithm>
#include <cassert>
#include <vector>

// rules: SLV-52
// expect: silver: std::all_of
int none_to_check() {
  std::vector<int> marks;
  bool yes = std::all_of(marks.begin(), marks.end(), [](int m) { return m < 0; });
  assert(yes);
  return yes ? 1 : 0;
}

// rules: SLV-52
// expect: silver: std::any_of
int none_to_find() {
  std::vector<int> marks;
  bool yes = std::any_of(marks.begin(), marks.end(), [](int m) { return m < 0; });
  assert(!yes);
  return yes ? 1 : 0;
}

// rules: SLV-52
// expect: stone: not silver: assertion '!yes'
int none_to_check_wrong() {
  std::vector<int> marks;
  bool yes = std::all_of(marks.begin(), marks.end(), [](int m) { return m < 0; });
  assert(!yes);
  return yes ? 1 : 0;
}

// One element that makes the predicate true, and one that makes it false.
// rules: SLV-52
// expect: silver: std::all_of
int one_negative() {
  std::vector<int> marks{-1};
  bool yes = std::all_of(marks.begin(), marks.end(), [](int m) { return m < 0; });
  assert(yes);
  return yes ? 1 : 0;
}

// rules: SLV-52
// expect: silver: std::any_of
int one_positive() {
  std::vector<int> marks{1};
  bool yes = std::any_of(marks.begin(), marks.end(), [](int m) { return m < 0; });
  assert(!yes);
  return yes ? 1 : 0;
}

// The lambda divides by its argument: not proved for every argument.
// rules: SLV-52
// expect: stone: not silver: line 63 is never reached in the proof
int would_divide() {
  std::vector<int> marks;
  return std::all_of(marks.begin(), marks.end(), [](int m) { return 10 / m > 0; }) ? 1 : 0;
}

// A branch no argument takes stays dead code.
// rules: SLV-52
// expect: stone: not silver: line 72 is never reached in the proof
int branch_never_taken() {
  std::vector<int> marks;
  return std::any_of(marks.begin(), marks.end(), [](int m) {
    if (m > 0 && m < 0) return true;
    return m == 7;
  }) ? 1 : 0;
}

// A capture: the lambda is not a function of its arguments alone.
// rules: SLV-52
// expect: stone: not silver: line 82 is never reached in the proof
int with_capture(int limit) {
  std::vector<int> marks;
  return std::any_of(marks.begin(), marks.end(), [limit](int m) { return m < limit; }) ? 1 : 0;
}
