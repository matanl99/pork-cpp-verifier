// pork-args: --silver
// std-trust: builtin
#include <algorithm>
#include <cassert>
#include <iterator>
#include <numeric>
#include <span>
#include <vector>

// rules: SLV-48, SLV-95
// expect: silver: assuming
void free_sort() {
  std::vector<int> scores{14, 8, 11};
  std::sort(std::begin(scores), std::end(scores));
  assert(scores[0] == 8 && scores[1] == 11 && scores[2] == 14);
}

// rules: SLV-48, SLV-95
// expect: silver: assuming
void free_stable_sort() {
  std::vector<int> scores{6, 9, 6};
  std::stable_sort(std::begin(scores), std::end(scores));
  assert(scores[0] == 6 && scores[1] == 6 && scores[2] == 9);
}

// rules: SLV-48
// expect: silver: assuming
void const_ends() {
  std::vector<int> fees{4, 3};
  const int sum = std::accumulate(std::cbegin(fees), std::cend(fees), 2);
  assert(sum == 9);
}

// rules: SLV-48
// expect: silver: assuming
void empty_range() {
  std::vector<int> scores;
  std::sort(scores.begin(), std::end(scores));
  assert(scores.empty());
}

// rules: SLV-48, SLV-95
// expect: stone: not silver (error): assertion 'scores[0] == 14'
void order_changed() {
  std::vector<int> scores{14, 8};
  std::sort(std::begin(scores), std::end(scores));
  assert(scores[0] == 14);
}

// STN-191 permits the whole data range, even when the size is dynamic.
// rules: STN-191, SLV-131
// expect: silver: assuming
void data_range() {
  std::vector<int> scores{6, 3};
  std::sort(scores.data(), scores.data() + scores.size());
  assert(scores[0] == 3);
}

// rules: STN-191
// expect: not-stone: only the range [c.data(), c.data() + c.size())
void fixed_offset(std::span<int> scores) {
  std::sort(scores.data(), scores.data() + 2);
}
