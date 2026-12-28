// pork-args: --silver
// std-trust: builtin
//
// SLV-48, SLV-130: std::all_of, std::any_of and std::none_of over positions
// in a std::array or a C array, to the array's true size, and the same calls
// over a std::vector for comparison.

#include <algorithm>
#include <array>
#include <cassert>
#include <vector>

// rules: SLV-48
// expect: silver: std::all_of
int all_positive() {
  std::array<int, 4> marks{3, 1, 3, 2};
  bool yes = std::all_of(marks.begin(), marks.end(), [](int m) { return m > 0; });
  assert(yes);
  return yes ? 1 : 0;
}

// rules: SLV-48
// expect: stone: not silver: assertion '!yes'
int all_positive_wrong() {
  std::array<int, 4> marks{3, 1, 3, 2};
  bool yes = std::all_of(marks.begin(), marks.end(), [](int m) { return m > 0; });
  assert(!yes);
  return yes ? 1 : 0;
}

// rules: SLV-48
// expect: silver: std::any_of
int some_one() {
  std::array<int, 4> marks{3, 1, 3, 2};
  bool yes = std::any_of(marks.begin(), marks.end(), [](int m) { return m == 1; });
  assert(yes);
  return yes ? 1 : 0;
}

// rules: SLV-48
// expect: stone: not silver: assertion '!yes'
int some_one_wrong() {
  std::array<int, 4> marks{3, 1, 3, 2};
  bool yes = std::any_of(marks.begin(), marks.end(), [](int m) { return m == 1; });
  assert(!yes);
  return yes ? 1 : 0;
}

// rules: SLV-48
// expect: silver: std::none_of
int no_negative() {
  std::array<int, 4> marks{3, 1, 3, 2};
  bool yes = std::none_of(marks.begin(), marks.end(), [](int m) { return m < 0; });
  assert(yes);
  return yes ? 1 : 0;
}

// rules: SLV-48
// expect: stone: not silver: assertion '!yes'
int no_negative_wrong() {
  std::array<int, 4> marks{3, 1, 3, 2};
  bool yes = std::none_of(marks.begin(), marks.end(), [](int m) { return m < 0; });
  assert(!yes);
  return yes ? 1 : 0;
}

// The only match is the last of 64 elements, past the vector model's 16.
// rules: SLV-48, SLV-130
// expect: silver: std::any_of
bool found_last() {
  std::array<int, 64> marks{};
  marks[63] = 5;
  bool yes = std::any_of(marks.begin(), marks.end(), [](int m) { return m == 5; });
  assert(yes);
  return yes;
}

// rules: SLV-48, SLV-130
// expect: stone: not silver: assertion '!yes'
bool found_last_wrong() {
  std::array<int, 64> marks{};
  marks[63] = 5;
  bool yes = std::any_of(marks.begin(), marks.end(), [](int m) { return m == 5; });
  assert(!yes);
  return yes;
}

// any_of may stop at the first match, but may also apply the predicate to
// the rest ("at most last - first applications", [alg.any.of]): it may see
// -1, where it divides by zero.
// rules: SLV-48
// expect: stone: not silver: division by zero
bool stops_early() {
  std::array<int, 2> marks{-2, -1};
  bool yes = std::any_of(marks.begin(), marks.end(), [](int m) { return 10 / (m + 1) < 0; });
  assert(yes);
  return yes;
}

// Without the match first, the predicate reaches -1.
// rules: SLV-48
// expect: stone: not silver: division by zero
bool runs_into_zero() {
  std::array<int, 2> marks{0, -1};
  return std::any_of(marks.begin(), marks.end(), [](int m) { return 10 / (m + 1) < 0; });
}

// A C array, and a part of a std::array.
// rules: SLV-48
// expect: silver: std::none_of
bool plain_array() {
  int marks[20] = {};
  marks[19] = 1;
  bool yes = std::none_of(marks, marks + 20, [](int m) { return m > 0; });
  assert(!yes);
  return yes;
}

// rules: SLV-48
// expect: silver: std::all_of
bool leading_part(std::array<int, 8> marks) {
  marks[7] = -3;
  for (int k = 0; k < 7; ++k) marks[k] = k;
  bool yes = std::all_of(marks.data(), marks.data() + 7, [](int m) { return m >= 0; });
  assert(yes);
  return yes;
}

// rules: SLV-48
// expect: silver: std::all_of
bool over_vector() {
  std::vector<int> marks{3, 1, 3, 2};
  bool yes = std::all_of(marks.begin(), marks.end(), [](int m) { return m > 0; });
  assert(yes);
  return yes;
}
