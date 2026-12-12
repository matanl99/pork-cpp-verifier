// The free functions that std.txt gives roles to (STN-77) are in the built-in
// std trust (STN-4): the loan model checks their intervals and results, and
// the code they run is checked as calls (STN-67).
// std-trust: builtin
#include <algorithm>
#include <iterator>
#include <numeric>
#include <string>
#include <vector>

int counter = 0;

// rules: STN-4, STN-77
// expect: stone: assuming std::iota, std::unique, std::vector
void numbered_unique(std::vector<int>& v) {
  std::iota(v.begin(), v.end(), 0);
  v.erase(std::unique(v.begin(), v.end()), v.end());
}

// rules: STN-4, STN-77
// expect: stone: assuming std::remove_if, std::vector
void drop_negative(std::vector<int>& v) {
  v.erase(std::remove_if(v.begin(), v.end(), [](int x) { return x < 0; }), v.end());
}

// rules: STN-4, STN-77
// expect: stone: assuming std::distance, std::min_element, std::vector
long size_plus_min(const std::vector<int>& v) {
  return std::distance(v.begin(), v.end()) + *std::min_element(v.begin(), v.end());
}

// rules: STN-4
// expect: stone: assuming std::all_of, std::is_sorted, std::vector
bool positive_sorted(const std::vector<int>& v) {
  return std::all_of(v.begin(), v.end(), [](int x) { return x > 0; }) && std::is_sorted(v.begin(), v.end());
}

// rules: STN-4, STN-77
// expect: stone: assuming std::_V2::rotate, std::stable_sort, std::vector
void sort_rotate(std::vector<int>& v) {
  std::stable_sort(v.begin(), v.end());
  std::rotate(v.begin(), v.begin() + 1, v.end());
}

// rules: STN-4
// expect: stone: assuming std::begin, std::end
int sum(std::vector<int>& v) {
  int s = 0;
  for (auto it = std::begin(v); it != std::end(v); ++it) s += *it;
  return s;
}

// The range of iota runs from one vector into another.
// rules: STN-77
// expect: not-stone: loans: the range (first, last) of 'std::iota' is 'a[*]' to 'b[*]', which are not known to be the same object
void mixed_range(std::vector<int>& a, std::vector<int>& b) { std::iota(a.begin(), b.end(), 0); }

// The predicate writes a global.
// rules: STN-67
// expect: not-stone: in lambda argument: uses variable 'counter' with static storage
void counting_predicate(std::vector<int>& v) {
  v.erase(std::remove_if(v.begin(), v.end(), [](int x) { ++counter; return x < 0; }), v.end());
}

// The result borrows v; push_back may reallocate.
// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'it' borrows 'v[*]' and is used later
int min_after_push(std::vector<int>& v) {
  auto it = std::min_element(v.begin(), v.end());
  v.push_back(1);
  return *it;
}
