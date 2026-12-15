#include <map>
#include <set>

// rules: STN-35
// expect: stone: assuming std::get
int sum_map(const std::map<int, int>& m) {
  int sum = 0;
  for (const auto& [key, value] : m) sum += key + value;
  return sum;
}

// rules: STN-35
// expect: stone: assuming type std::allocator
int sum_set(const std::set<int>& s) {
  int sum = 0;
  for (int value : s) sum += value;
  return sum;
}

// A map's element is std::pair<const K, V>: the value can be written
// through a reference, as through `it->second`.
// rules: STN-35
// expect: stone: assuming type std::allocator, type std::less, type std::map, type std::pair
void mutate_element(std::map<int, int>& m) {
  for (auto& entry : m) entry.second = 0;
}

// rules: STN-35
// expect: not-stone: changes 'm' while the range-for iterator borrows
void mutate_map(std::map<int, int>& m) {
  for (const auto& entry : m) m.clear();
}

// rules: STN-35
// expect: not-stone: requires the container's element type
int converted_elements(const std::set<int>& s) {
  int count = 0;
  for (long value : s) count += value != 0;
  return count;
}

// rules: STN-35
// expect: stone: assuming std::get
void bump_values(std::map<int, int>& m) {
  for (auto& [key, value] : m) value += key;
}

// rules: STN-35, STN-62
// expect: not-stone: changes 'm' while '[key, value]' borrows 'm[*]'
void clear_while_writing(std::map<int, int>& m) {
  for (auto& [key, value] : m) {
    m.clear();
    value = 0;
  }
}

// rules: STN-35
// expect: not-stone: range-for structured bindings require auto& or const auto&
void copied_bindings(std::map<int, int>& m) {
  for (auto [key, value] : m) value = key;
}
