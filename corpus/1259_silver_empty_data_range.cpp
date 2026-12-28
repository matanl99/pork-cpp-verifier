// pork-args: --silver
// std-trust: builtin
#include <algorithm>
#include <cassert>
#include <numeric>
#include <span>
#include <string>
#include <vector>

// Both boundaries are the end, even for a nonempty container.
// rules: SLV-131
// expect: silver: assuming
void keep_last() {
  std::vector<int> readings{18, 27};
  std::fill(readings.data() + readings.size(), readings.data() + readings.size(), 0);
  assert(readings[0] == 18 && readings[1] == 27);
}

// rules: SLV-131
// expect: stone: not silver (error): assertion
void not_overwritten() {
  std::vector<int> readings{18, 27};
  std::fill(readings.data() + readings.size(), readings.data() + readings.size(), 0);
  assert(readings[1] == 0);
}

// rules: SLV-131
// expect: silver: assuming
void keep_seed() {
  std::vector<int> costs{9, 12};
  const auto sum = std::accumulate(costs.data() + costs.size(), costs.data() + costs.size(), 5);
  assert(sum == 5);
}

// rules: SLV-131
// expect: stone: not silver (error): assertion
void not_totalled() {
  std::vector<int> costs{9, 12};
  const auto sum = std::accumulate(costs.data() + costs.size(), costs.data() + costs.size(), 5);
  assert(sum == 26);
}

// rules: SLV-131
// expect: silver: assuming
void keep_text() {
  std::string text = "qr";
  std::reverse(text.data() + text.size(), text.data() + text.size());
  assert(text[0] == 'q');
}

// rules: SLV-131
// expect: silver: assuming
void keep_span() {
  int marks[2]{7, 3};
  std::span<int> part{marks};
  std::sort(part.data() + part.size(), part.data() + part.size());
  assert(part[0] == 7);
}

// rules: SLV-131
// expect: silver: assuming
void other_positions() {
  std::vector<int> marks{7, 3};
  std::fill(marks.data(), marks.data(), 1);
  assert(marks[0] == 7);
  std::sort(marks.data(), marks.data() + marks.size());
  assert(marks[0] == 3);
}
