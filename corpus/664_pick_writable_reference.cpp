// std-trust: builtin
//
// STN-10: a function returning `T&` into one of several writable reference
// parameters (`int& pick(int& a, int& b, bool c)`). A call of it is a path
// to each of those arguments: writing the result writes each of them, as
// far as the checks are concerned. A local reference bound to it refers to
// each of those arguments: a write through it writes each, and the loan
// model holds a loan of each.

#include <string>
#include <utility>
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

// rules: STN-21
// expect: stone
void add_to(int& x, int& y) { x += y; }

struct Pair {
  int x;
  int y;
};

// rules: STN-10
// expect: stone
Pair& pick_pair(Pair& a, Pair& b, bool c) { return c ? a : b; }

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

// rules: STN-10, STN-31
// expect: stone
int bind_picked(int a, int b) {
  int& r = pick(a, b, true);
  r = 9;
  return a;
}

// rules: STN-10, STN-31
// expect: stone
int bind_and_inc(int a, int b, bool c) {
  int& r = pick(a, b, c);
  inc(r);
  ++r;
  return a + b;
}

// rules: STN-10, STN-31
// expect: stone
int bind_field(Pair a, Pair b, bool c) {
  Pair& r = pick_pair(a, b, c);
  r.x = 3;
  return a.x + b.x;
}

// rules: STN-10, STN-31
// expect: stone: assuming
void bind_longer(std::string& a, std::string& b) {
  std::string& r = longer(a, b);
  r += "x";
}

// --- Rejected ---------------------------------------------------------------

// rules: STN-10
// expect: not-stone: returns a reference to 'y', which does not outlive the call
int& pick_value(int& x, int y) { return pick(x, y, true); }

// rules: STN-10, STN-62
// expect: not-stone: loans: operands 'b' and 'b' of the call to 'add_to' may be the same object and one is changed (line 127)
int bind_and_pass_other(int a, int b) {
  int& r = pick(a, b, true);
  add_to(r, b);
  return a;
}

// rules: STN-10, STN-62
// expect: not-stone: loans: changes 'b' while 'r' borrows 'b[*]' and is used later (changed at line 135, used at line 136)
int bind_then_grow_other(std::vector<int>& a, std::vector<int>& b) {
  int& r = head_of(a, b, true);
  b.push_back(1);
  return r;
}

// rules: STN-10, STN-57
// expect: not-stone: 'r' is used after std::move(b)
int bind_then_move_other(int a, int b) {
  int& r = pick(a, b, true);
  int c = std::move(b);
  r = c;
  return a;
}

// rules: STN-10, STN-36
// expect: not-stone: local reference 'q' must be bound to a variable, a field, a temporary or an element
int bind_again(int a, int b) {
  int& r = pick(a, b, true);
  int& q = r;
  q = 2;
  return a;
}

// rules: STN-10
// expect: not-stone: returns a reference that is not a field of *this or a const& parameter
int& return_bound(int& a, int& b) {
  int& r = pick(a, b, true);
  return r;
}

// rules: STN-10, STN-154
// expect: not-stone: loans: operand 'a.x' of the call to 'lambda_writes_field(Pair, Pair)::(lambda)::operator()' may be changed by the call through what the lambda captures by reference ('a.x') (line 172)
int lambda_writes_field(Pair a, Pair b) {
  auto g = [&](int& z) {
    Pair& r = pick_pair(b, a, true);
    r.x = 1;
    z = 2;
  };
  g(a.x);
  return a.x + b.x;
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
               {"bind_picked", [] { return bind_picked(1, 2) == 9 ? 0 : 1; }},
               {"bind_and_inc", [] { return bind_and_inc(1, 2, false) == 5 ? 0 : 1; }},
               {"bind_field", [] { return bind_field({1, 0}, {2, 0}, false) == 4 ? 0 : 1; }},
               {"bind_longer", [] {
                  std::string a = "a", b = "bc";
                  bind_longer(a, b);
                  return a == "a" && b == "bcx" ? 0 : 1;
                }},
               {"read_then_grow", [] {
                  std::vector<int> a{1}, b{2};
                  a.shrink_to_fit();
                  return read_then_grow(a, b) == 1 ? 0 : 1;
                }});
#endif
