// STN-138: iteratorn från a.insert(p, ...) och a.emplace(p, ...) pekar in i a,
// inte in i argumenten.

#include <string>
#include <vector>

// rules: STN-138
// expect: stone: assuming
int from_temporary(std::vector<int> v) {
  auto it = v.insert(v.begin(), 7);
  return *it;
}

// rules: STN-138
// expect: stone: assuming
int from_local(std::vector<std::string> v) {
  std::string s = "a";
  auto it = v.insert(v.begin(), s);
  s = "bcd";
  return static_cast<int>(it->size());
}

// rules: STN-138
// expect: stone: assuming
int emplaced(std::vector<std::string> v) {
  auto it = v.emplace(v.end(), "abc");
  return static_cast<int>(it->size());
}

// rules: STN-138
// expect: not-stone: loans: changes 'v' while 'it' borrows 'v[*]'
int grows_after(std::vector<int> v) {
  auto it = v.insert(v.begin(), 7);
  v.push_back(1);
  return *it;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"from_temporary", [] { return from_temporary({1}) == 7 ? 0 : 1; }},
    {"from_local", [] { return from_local({}) == 1 ? 0 : 1; }},
    {"emplaced", [] { return emplaced({}) == 3 ? 0 : 1; }},
    {"grows_after", [] { return grows_after({}) == 7 ? 0 : 1; }})
#endif
