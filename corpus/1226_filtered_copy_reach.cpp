// pork-args: --silver --no-warnings
// std-trust: builtin
// STN-191: the filtering copies write only the kept elements, so a
// destination shorter than the range is Silver's to check (SLV-222/223).
#include <algorithm>
#include <array>
#include <iterator>

// rules: STN-191
// expect: silver: assuming
bool odd_into_three() {
  std::array<int, 5> src{1, 2, 3, 4, 5};
  std::array<int, 3> dst{};
  std::copy_if(src.begin(), src.end(), dst.begin(), [](int x) { return x % 2 == 1; });
  return dst[2] == 5;
}

// rules: STN-191
// expect: too_many_kept: stone: not silver (error): precondition of 'std::copy_if': the destination has room
bool too_many_kept() {
  std::array<int, 5> src{1, 2, 3, 4, 5};
  std::array<int, 3> dst{};
  std::copy_if(src.begin(), src.end(), dst.begin(), [](int x) { return x > 1; });
  return dst[0] == 2;
}

// rules: STN-191
// expect: silver: assuming
bool ones_left_out() {
  std::array<int, 5> src{1, 2, 1, 2, 1};
  std::array<int, 2> dst{};
  std::remove_copy(src.begin(), src.end(), dst.begin(), 1);
  return dst[1] == 2;
}

// rules: STN-191
// expect: twos_left_out: stone: not silver (error): precondition of 'std::remove_copy_if': the destination has room
bool twos_left_out() {
  std::array<int, 5> src{1, 2, 1, 2, 1};
  std::array<int, 2> dst{};
  std::remove_copy_if(src.begin(), src.end(), dst.begin(), [](int x) { return x == 2; });
  return dst[0] == 1;
}

// rules: STN-191
// expect: stone: assuming
bool runs_into_three() {
  std::array<int, 5> src{1, 1, 2, 2, 3};
  std::array<int, 3> dst{};
  std::unique_copy(src.begin(), src.end(), dst.begin());
  return dst[2] == 3;
}

// rules: STN-191
// expect: silver: assuming
bool builtin_odd_into_three() {
  int src[5] = {1, 2, 3, 4, 5};
  int dst[3] = {};
  std::copy_if(std::begin(src), std::end(src), std::begin(dst), [](int x) { return x % 2 == 1; });
  return dst[2] == 5;
}

// copy writes the whole range: still Stone's.
// rules: STN-191
// expect: not-stone: calls std::copy so that it may reach 5 positions
bool all_into_three() {
  std::array<int, 5> src{1, 2, 3, 4, 5};
  std::array<int, 3> dst{};
  std::copy(src.begin(), src.end(), dst.begin());
  return dst[0] == 1;
}
