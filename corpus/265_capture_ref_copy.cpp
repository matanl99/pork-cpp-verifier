// STN-146: a lambda may capture a local reference by copy (`[r]`): the copy
// reads the target when the lambda is made (the loan model sees the read),
// and the lambda then holds a value of its own, whatever happens to the target.
// A capture by reference (`[&r]`) borrows what r refers to.
// pork-args: --silver --vector-growth=0
// (--vector-growth=0: fallen prövar själva gränsen --vector-bound, SLV-85)
#include <cassert>
#include <string>
#include <vector>
#include <pork/annotations.hpp>

// Kopian tas före push_back: lambdan pekar inte in i v.
// rules: STN-146
// expect: stone: not silver: std::vector may grow beyond
int copy_before_growth(std::vector<int>& v) {
  PORK_PRE(!v.empty());
  int& r = v[0];
  auto f = [r] { return r; };
  v.push_back(1);
  return f();
}

// Läsningen när lambdan skapas är en vanlig läsning av r: efter push_back dinglar r.
// rules: STN-146
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]' and is used later
int copy_after_growth(std::vector<int>& v) {
  PORK_PRE(!v.empty());
  int& r = v[0];
  v.push_back(1);
  auto f = [r] { return r; };
  return f();
}

// Kopian ändras inte när målet ändras.
// rules: STN-146
// expect: silver
int snapshot(int x) {
  int y = x;
  int& r = y;
  auto f = [r] { return r; };
  // expect-warning: the assignment to 'y' has no effect
  r = 7;
  assert(f() == x);
  return f();
}

// rules: STN-146
// expect: stone: not silver: assertion 'f() == 7'
int snapshot_wrong(int x) {
  int y = x;
  int& r = y;
  auto f = [r] { return r; };
  // expect-warning: the assignment to 'y' has no effect
  r = 7;
  assert(f() == 7);
  return 0;
}

// En klass: kopian är en egen sträng.
// rules: STN-146
// expect: stone: not silver: std::string may grow beyond
std::size_t string_copy(std::string& s) {
  const std::string& r = s;
  auto f = [r] { return r.size(); };
  s += "abc";
  return f();
}

// A capture by reference of a local reference borrows what it refers to.
// rules: STN-146
// expect: silver
int by_reference(int x) {
  int y = x;
  int& r = y;
  auto f = [&r] { return r; };
  return f();
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"copy_before_growth", [] { std::vector<int> v{4}; return copy_before_growth(v) == 4 ? 0 : 1; }},
    {"copy_after_growth", [] { std::vector<int> v{4}; return copy_after_growth(v) == 4 ? 0 : 1; }},
    {"snapshot", [] { return snapshot(3) == 3 ? 0 : 1; }},
    {"snapshot_wrong", [] { return snapshot_wrong(3); }},
    {"string_copy", [] { std::string s = "xy"; return string_copy(s) == 2 ? 0 : 1; }},
    {"by_reference", [] { return by_reference(3) == 3 ? 0 : 1; }})
#endif
