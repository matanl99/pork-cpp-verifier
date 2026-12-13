// STN-89: an iterator of a std container that is a class (vector, string,
// list, map, deque) has no null in the loan model, so one made with no
// position (`It it;`, `It{}`, `It()`) is rejected where it is made: it is
// singular, and dereferencing, stepping or comparing it is undefined
// ([iterator.requirements.general]/7). An iterator whose default is a real
// end (of a stream, a regex search, a directory walk) is not singular.
// std-trust: builtin
#include <deque>
#include <list>
#include <map>
#include <string>
#include <vector>

using Ints = std::vector<int>;

// rules: STN-89
// expect: not-stone: makes a std::vector<int>::iterator with no position, a singular iterator, which may not be dereferenced, stepped or compared ([iterator.requirements.general]/7, STN-89)
int read_unset() {
  std::vector<int>::iterator it{};
  return *it;
}
// rules: STN-89
// expect: not-stone: makes a Ints::iterator with no position
int read_default() {
  Ints::iterator it;
  return *it;
}
// rules: STN-89
// expect: not-stone: makes a std::list<int>::iterator with no position
int step_unset() {
  std::list<int>::iterator it{};
  ++it;
  return 0;
}
// rules: STN-89
// expect: not-stone: makes a std::string::iterator with no position
bool compare_unset(std::string& s) {
  std::string::iterator it{};
  return it == s.end();
}
// rules: STN-89
// expect: not-stone: makes a std::map<int, int>::iterator with no position
int arrow_unset() {
  std::map<int, int>::iterator it;
  return it->second;
}
// rules: STN-89
// expect: not-stone: makes a Ints::reverse_iterator with no position
int reverse_unset() {
  Ints::reverse_iterator it{};
  return *it;
}
// rules: STN-89
// expect: not-stone: makes a std::deque<int>::const_iterator with no position
int temporary_unset() { return *std::deque<int>::const_iterator(); }
// Set on one path only: rejected where it is made, not followed.
// rules: STN-89
// expect: not-stone: makes a Ints::iterator with no position
int set_later(Ints& v, bool c) {
  Ints::iterator it{};
  if (c) it = v.begin();
  return v.empty() ? 0 : *it;
}

// rules: STN-89
// expect: stone: assuming std::vector
int from_begin(Ints& v) {
  Ints::iterator it = v.begin();
  return v.empty() ? 0 : *it;
}
// rules: STN-89
// expect: stone: assuming std::vector
int copied(const Ints& v) {
  auto it = v.begin();
  auto jt = it;
  return v.empty() ? 0 : *jt;
}
// rules: STN-89
// expect: stone: assuming std::list
long walk(const std::list<int>& l) {
  long s = 0;
  for (std::list<int>::const_iterator it = l.begin(); it != l.end(); ++it) s += *it % 1000;
  return s;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"from_begin", [] { Ints v{7, 8}; return from_begin(v) == 7 ? 0 : 1; }},
               {"copied", [] { return copied({5}) == 5 ? 0 : 1; }},
               {"walk", [] { return walk({1, 2, 3}) == 6 ? 0 : 1; }})
#endif
