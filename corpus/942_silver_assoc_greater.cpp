// pork-args: --silver
//
// SLV-58: std::set and std::map with std::greater<K> as their comparison
// keep their keys in descending order: begin() is the largest key, and
// lower_bound finds the first key not greater than its argument. Each
// case divides by a value that is zero only if the order were wrong; the
// cases that expect the wrong order find the division by zero.

// std-trust: builtin
#include <functional>
#include <map>
#include <set>
#include <string>

namespace assoc_greater {

// rules: SLV-58
// expect: silver: assuming std::set size <= 16
int first_is_largest(std::set<int, std::greater<int>> s) {
  s.clear();
  s.insert(1);
  s.insert(2);
  return 10 / (*s.begin() - 1);
}

// rules: SLV-58
// expect: stone: not silver (error): division by zero
int first_is_not_smallest(std::set<int, std::greater<int>> s) {
  s.clear();
  s.insert(1);
  s.insert(2);
  return 10 / (*s.begin() - 2);
}

// rules: SLV-58
// expect: silver: assuming std::map size <= 16
int lower_bound_descending(std::map<int, int, std::greater<int>> m) {
  m.clear();
  m[7] = 1;
  m[5] = 2;
  m[3] = 3;
  auto it = m.lower_bound(6);
  return 10 / (it->first - 3);
}

// rules: SLV-58
// expect: stone: not silver (error): division by zero
int lower_bound_finds_five(std::map<int, int, std::greater<int>> m) {
  m.clear();
  m[7] = 1;
  m[5] = 2;
  m[3] = 3;
  auto it = m.lower_bound(6);
  return 10 / (it->first - 5);
}

// rules: SLV-58
// expect: silver: assuming
int first_string(std::set<std::string, std::greater<std::string>> s) {
  s.clear();
  s.insert("a");
  s.insert("bb");
  const std::string first = *s.begin();
  return 10 / (static_cast<int>(first.size()) - 1);
}

// The transparent std::greater<> is not translated yet.
// rules: SLV-58
// expect: stone: not silver (not supported yet): Silver does not handle std::set with a custom comparison or hash
int transparent(const std::set<int, std::greater<>>& s) {
  return s.empty() ? 0 : *s.begin();
}

}  // namespace assoc_greater
