// std-trust: builtin
// A range-for over a std::flat_map or std::flat_multimap (STN-35): its
// elements are pairs of references made on each iteration, so the loop
// variable is a copy of its value_type, std::pair<K, V>.
#include <deque>
#include <flat_map>
#include <functional>
#include <string>
#include <utility>
#include <vector>

// rules: STN-35
// expect: stone: assuming type std::allocator, type std::flat_map
int sum_values(const std::flat_map<int, int>& scores) {
  int sum = 0;
  for (std::pair<int, int> entry : scores) sum += entry.second;
  return sum;
}

// rules: STN-35
// expect: stone: assuming std::basic_string::size
std::size_t name_lengths(const std::flat_multimap<std::string, int>& names) {
  std::size_t total = 0;
  for (const std::pair<std::string, int> entry : names) total += entry.first.size();
  return total;
}

// Writing the copy does not write the map.
// rules: STN-35
// expect: stone: assuming type std::allocator, type std::flat_map
int doubled_sum(std::flat_map<int, int> scores) {
  int sum = 0;
  for (std::pair<int, int> entry : scores) {
    entry.second *= 2;
    sum += entry.second;
  }
  return sum;
}

// rules: STN-35
// expect: stone: assuming type std::allocator, type std::deque, type std::flat_map
int deque_backed(const std::flat_map<int, int, std::less<int>, std::deque<int>, std::deque<int>>& scores) {
  int sum = 0;
  for (std::pair<int, int> entry : scores) sum += entry.first;
  return sum;
}

// --- Rejected ---

// rules: STN-35
// expect: not-stone: requires a copy of its value_type, std::pair<K, V>
int by_bindings(const std::flat_map<int, int>& scores) {
  int sum = 0;
  for (const auto& [key, value] : scores) sum += key + value;
  return sum;
}

// A copy of the element is still a pair of references: v writes the map.
// rules: STN-35
// expect: not-stone: requires a copy of its value_type, std::pair<K, V>
void reset_values(std::flat_map<int, int>& scores) {
  for (auto [key, value] : scores) value = key;
}

// rules: STN-35
// expect: not-stone: requires a copy of its value_type, std::pair<K, V>
long widened(const std::flat_map<int, int>& scores) {
  long sum = 0;
  for (std::pair<long, long> entry : scores) sum += entry.second;
  return sum;
}

// rules: STN-35, STN-62
// expect: not-stone: loans: changes 'scores' while the range-for iterator borrows 'scores[*]'
int grows(std::flat_map<int, int> scores) {
  int sum = 0;
  for (std::pair<int, int> entry : scores) {
    sum += entry.second;
    scores.emplace(sum, 1);
  }
  return sum;
}

template <class T>
struct Keys : std::vector<T> {
  using std::vector<T>::vector;
};

// rules: STN-35
// expect: not-stone: with key or value containers that are not the standard library's
int own_storage(const std::flat_map<int, int, std::less<int>, Keys<int>, std::vector<int>>& scores) {
  int sum = 0;
  for (std::pair<int, int> entry : scores) sum += entry.second;
  return sum;
}
