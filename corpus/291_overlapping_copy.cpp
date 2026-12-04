// STN-157: kopiering inom samma objekt när målet ligger före (copy, move)
// eller efter (copy_backward, move_backward) källan.
#include <algorithm>
#include <utility>
#include <vector>

// rules: STN-157
// expect: stone: assuming
void shift_left(std::vector<int>& v) {
  if (v.size() < 2) return;
  std::copy(v.begin() + 1, v.end(), v.begin());
}

// rules: STN-157
// expect: stone: assuming
void shift_right(std::vector<int>& v) {
  if (v.size() < 2) return;
  std::copy_backward(v.begin(), v.end() - 1, v.end());
}

// rules: STN-157
// expect: stone: assuming
void move_left(std::vector<int>& v) {
  if (v.size() < 3) return;
  std::move(v.begin() + 2, v.end(), v.begin());
}

// rules: STN-157
// expect: stone: assuming
void move_right(std::vector<int>& v) {
  if (v.size() < 2) return;
  std::move_backward(v.begin(), v.end() - 1, v.end());
}

// Målet ligger i [first, last).
// rules: STN-157, STN-77
// expect: not-stone: loans: iterator arguments 1 and 3 of 'std::copy' may point into the same object
void copy_into_source(std::vector<int>& v) {
  if (v.size() < 2) return;
  std::copy(v.begin(), v.end() - 1, v.begin() + 1);
}

// Målet ligger i (first, last].
// rules: STN-157, STN-77
// expect: not-stone: loans: iterator arguments 1 and 3 of 'std::copy_backward' may point into the same object
void copy_backward_into_source(std::vector<int>& v) {
  if (v.size() < 2) return;
  std::copy_backward(v.begin() + 1, v.end(), v.end() - 1);
}

// copy_if: intervallen får inte överlappa alls.
// rules: STN-157, STN-77
// expect: not-stone: loans: iterator arguments 1 and 3 of 'std::copy_if' may point into the same object
void copy_if_left(std::vector<int>& v) {
  if (v.size() < 2) return;
  std::copy_if(v.begin() + 1, v.end(), v.begin(), [](int x) { return x > 0; });
}

// Konstanten är inte större än noll.
// rules: STN-157, STN-77
// expect: not-stone: loans: iterator arguments 1 and 3 of 'std::copy' may point into the same object
void copy_same_position(std::vector<int>& v) {
  if (v.size() < 2) return;
  std::copy(v.begin() + 0, v.end(), v.begin());
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"shift_left", [] { std::vector<int> v{1, 2, 3}; shift_left(v); return v == std::vector<int>{2, 3, 3} ? 0 : 1; }},
               {"shift_right", [] { std::vector<int> v{1, 2, 3}; shift_right(v); return v == std::vector<int>{1, 1, 2} ? 0 : 1; }},
               {"move_left", [] { std::vector<int> v{1, 2, 3, 4}; move_left(v); return v[0] == 3 && v[1] == 4 ? 0 : 1; }},
               {"move_right", [] { std::vector<int> v{1, 2, 3}; move_right(v); return v[1] == 1 && v[2] == 2 ? 0 : 1; }})
#endif
