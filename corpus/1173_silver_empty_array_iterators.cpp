// pork-args: --silver
//
// SLV-134: the iterators of a std::array<T, 0> are index 0: begin() ==
// end(), so the algorithms over [begin(), end()) do nothing and are proved.
// Its C struct keeps one unused element (SLV-79); stepping or reading
// through a position stays a finding (here Stone's, STN-39).

// std-trust: builtin
#include <algorithm>
#include <array>
#include <functional>
#include <iterator>
#include <numeric>

// rules: SLV-134
// expect: silver: assuming std::array
int sorted_nothing(void) {
  std::array<int, 0> slots{};
  std::sort(slots.begin(), slots.end(), std::greater<>{});
  std::stable_sort(slots.begin(), slots.end());
  return static_cast<int>(slots.size());
}

// rules: SLV-134
// expect: silver: assuming std::accumulate
int total_of_none(void) {
  std::array<int, 0> slots{};
  std::fill(slots.begin(), slots.end(), 7);
  return std::accumulate(slots.begin(), std::prev(slots.end(), 0), 3);
}

// A reversed range of an empty array is still empty.
// rules: SLV-134
// expect: silver: assuming std::array
int reversed_nothing(void) {
  std::array<int, 0> slots{};
  std::sort(slots.end(), slots.begin());
  return 0;
}

// rules: SLV-134, STN-39
// expect: not-stone: loans: dereferences a pointer, which may be null or one past the end
int first_of_none(void) {
  std::array<int, 0> slots{};
  return *slots.begin();
}

// rules: SLV-134, STN-39
// expect: not-stone: loans: steps a pointer, which may be null or one past the end
int past_none(int n) {
  std::array<int, 0> slots{};
  std::fill(slots.begin(), std::next(slots.begin(), n), 1);
  return 0;
}
