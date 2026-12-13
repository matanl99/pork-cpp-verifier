// pork-args: --silver
// std-trust: builtin
//
// SLV-58: a std::map, std::set, std::unordered_map or std::unordered_set
// built in the function from nothing is empty; what is put in it and asked
// of it afterwards is modelled as for a parameter.

#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>

// rules: SLV-58
// expect: silver: assuming
int stored(int v) {
  std::unordered_map<int, int> m;
  m.emplace(1, v);
  return m.at(1);
}

// rules: SLV-58
// expect: silver: assuming
int stored_by_name(int v) {
  std::unordered_map<std::string, int> m;
  m.emplace("a", v);
  return m.at("a");
}

// A key that was never inserted: at() throws.
// rules: SLV-58
// expect: stone: not silver: std::map::at throws std::out_of_range: no such key
// expect[esbmc]: stone: not silver
int not_stored(int v) {
  std::map<int, int> m;
  m.emplace(1, v);
  return m.at(2);
}

// Counting: two equal keys share one element.
// rules: SLV-58
// expect: silver: assuming
int tally(int a, int b) {
  std::map<int, int> m;
  m[a] += 1;
  m[b] += 1;
  return m[a];
}

// rules: SLV-58
// expect: silver: assuming
bool seen(int a) {
  std::unordered_set<int> s{};
  s.insert(3);
  return s.contains(a);
}

// rules: SLV-58
// expect: silver: assuming
std::size_t nothing_yet() {
  std::set<int> s;
  return s.size();
}
