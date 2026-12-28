// std-trust: builtin
#include <algorithm>
#include <functional>
#include <vector>

// A std::ranges algorithm object takes the end pointer as the end of its
// range, as the std function of the same name does.
// rules: STN-39
// expect: stone: assuming
int fold_all() {
  std::vector<int> readings{1, 2};
  return std::ranges::fold_left(readings.data(), readings.data() + readings.size(), 5, std::plus<>{});
}

// Both bounds are the end: an empty range, and the result is discarded.
// rules: STN-39
// expect: stone: assuming
void visit_none() {
  std::vector<int> readings{2, 5};
  std::ranges::for_each(readings.data() + readings.size(), readings.data() + readings.size(),
                        [](int& r) { r = 9; });
}

// rules: STN-39
// expect: stone: assuming
int fold_none() {
  std::vector<int> readings{2, 5};
  return std::ranges::fold_left(readings.data() + readings.size(), readings.data() + readings.size(), 5,
                                std::plus<>{});
}

// The initial value is no bound of the range: the end stays rejected there.
// rules: STN-39
// expect: not-stone: may be one past the end
int fold_from_end() {
  std::vector<int> readings{2, 5};
  int* end = readings.data() + readings.size();
  return std::ranges::fold_left(readings.data(), readings.data() + 1, *end, std::plus<>{});
}

// The result keeps the end (`in`): returning it is a loan of the local.
// rules: STN-39
// expect: not-stone: loans: returns a loan
int* visit_keeps_end() {
  std::vector<int> readings{2, 5};
  return std::ranges::for_each(readings.data(), readings.data() + readings.size(), [](int&) {}).in;
}
