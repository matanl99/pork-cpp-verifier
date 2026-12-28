// std-trust: builtin
#include <algorithm>
#include <array>
#include <iterator>
#include <ranges>
#include <vector>

// rules: STN-62
// expect: stone: assuming
int count_matches(std::vector<int>& data, int k) {
  const auto bounds = std::equal_range(data.begin(), data.end(), k);
  return std::distance(bounds.first, bounds.second);
}

// rules: STN-62, STN-123
// expect: stone: assuming
int past_key(std::array<int, 5>& data, int k) {
  const auto bounds = std::equal_range(data.begin(), data.end(), k);
  return std::distance(data.begin(), bounds.second);
}

// rules: STN-62
// expect: stone: assuming
int offset(std::vector<int>& data, int k) {
  const auto bounds = std::ranges::equal_range(data, k);
  return std::ranges::distance(data.begin(), bounds.end());
}

// rules: STN-62
// expect: stone: assuming
bool any(std::vector<int>& data, int k) {
  return std::equal_range(data.begin(), data.end(), k).first != data.end();
}

// rules: STN-62
// expect: not-stone: loans
bool mixed(std::vector<int>& a, std::vector<int>& b) {
  auto r = std::equal_range(a.begin(), b.end(), 0);
  return r.first == a.begin();
}

// rules: STN-62
// expect: not-stone: loans
bool invalidated(std::vector<int>& data) {
  auto r = std::equal_range(data.begin(), data.end(), 0);
  data.clear();
  return r.second == data.end();
}

// rules: STN-62
// expect: not-stone: loans
bool wrong_source(std::vector<int>& a, std::vector<int>& b) {
  auto r = std::equal_range(a.begin(), a.end(), 0);
  return r.first == b.end();
}

// rules: STN-123
// expect: not-stone: write access through pointer field
void write(std::array<int, 5>& data) {
  const auto bounds = std::equal_range(data.begin(), data.end(), 5);
  *bounds.first = 0;
}

// rules: STN-62
// expect: not-stone: loans
bool other_range(std::vector<int>& data, std::vector<int>& other) {
  auto r = std::ranges::equal_range(data, 7);
  return r.end() == other.end();
}
