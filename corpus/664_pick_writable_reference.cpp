// std-trust: builtin
//
// STN-10: a function returning `T&` into one of several writable reference
// parameters (`int& pick(int& a, int& b, bool c)`). A call of it is a path
// to each of those arguments: writing the result writes each of them, as
// far as the checks are concerned. A local reference bound to it is not
// supported yet: it would refer to more than one object.

#include <string>
#include <vector>

// rules: STN-10
// expect: stone
int& pick(int& a, int& b, bool c) { return c ? a : b; }

// rules: STN-10
// expect: stone: assuming
std::string& longer(std::string& a, std::string& b) { return a.size() >= b.size() ? a : b; }

// rules: STN-10
// expect: stone: assuming
int& head_of(std::vector<int>& a, std::vector<int>& b, bool c) { return c ? a[0] : b[0]; }

// rules: STN-21
// expect: stone
void inc(int& x) { ++x; }

// --- Allowed ----------------------------------------------------------------

// rules: STN-10
// expect: stone
int set_picked(int a, int b) {
  pick(a, b, true) = 9;
  return a + b;
}

// rules: STN-10
// expect: stone
int inc_picked(int a, int b) {
  ++pick(a, b, false);
  return a + b;
}

// rules: STN-10
// expect: stone
int add_picked(int a, int b) {
  pick(a, b, true) += a;
  return a;
}

// rules: STN-10
// expect: stone: assuming
void set_longer(std::string& a, std::string& b) { longer(a, b) = "x"; }

// rules: STN-10
// expect: stone: assuming
void set_head(std::vector<int>& a, std::vector<int>& b) { head_of(a, b, true) = 3; }

// rules: STN-10
// expect: stone
int& pick_again(int& x, int& y) { return pick(x, y, true); }

// rules: STN-10, STN-145
// expect: stone
int inc_nested(int a, int b) {
  inc(pick(a, b, true));
  return a;
}

// --- Rejected ---------------------------------------------------------------

// rules: STN-10
// expect: not-stone: returns a reference to 'y', which does not outlive the call
int& pick_value(int& x, int y) { return pick(x, y, true); }

// rules: STN-10, STN-31
// expect: not-stone: local reference 'r' may refer to more than one object
int bind_picked(int a, int b) {
  int& r = pick(a, b, true);
  r = 9;
  return a;
}

// rules: STN-10, STN-62
// expect: not-stone: loans: changes 'a' while 'r' borrows 'a[*]' and is used later
int read_then_grow(std::vector<int>& a, std::vector<int>& b) {
  const int& r = head_of(a, b, true);
  a.push_back(1);
  return r;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"set_picked", [] { return set_picked(1, 2) == 11 ? 0 : 1; }},
               {"inc_picked", [] { return inc_picked(1, 2) == 4 ? 0 : 1; }},
               {"add_picked", [] { return add_picked(3, 2) == 6 ? 0 : 1; }},
               {"set_longer", [] {
                  std::string a = "ab", b = "c";
                  set_longer(a, b);
                  return a == "x" && b == "c" ? 0 : 1;
                }},
               {"set_head", [] {
                  std::vector<int> a{1}, b{2};
                  set_head(a, b);
                  return a[0] == 3 && b[0] == 2 ? 0 : 1;
                }},
               {"inc_nested", [] { return inc_nested(1, 2) == 2 ? 0 : 1; }},
               {"read_then_grow", [] {
                  std::vector<int> a{1}, b{2};
                  a.shrink_to_fit();
                  return read_then_grow(a, b) == 1 ? 0 : 1;
                }});
#endif
