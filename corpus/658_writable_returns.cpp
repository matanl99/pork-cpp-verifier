// std-trust: builtin
//
// STN-10, STN-11: a free function may return `T&` or `T*` (not const) to a
// value type into a reference parameter. The caller holds a writable loan
// of the argument: changing the argument while the result is used is
// rejected, and so is passing both to one call where one is written.

#include <cstddef>
#include <map>
#include <memory>
#include <vector>

struct Point {
  int x;
  int y;
};

// --- The functions -----------------------------------------------------------

// rules: STN-10
// expect: stone: assuming
int& first(std::vector<int>& v) { return v[0]; }

// rules: STN-10
// expect: stone: assuming
int& at(std::vector<int>& v, std::size_t i) { return v[i]; }

// rules: STN-10
// expect: stone
int& x_of(Point& p) { return p.x; }

// rules: STN-10
// expect: stone
int& pick(int& a, int& b, bool c) { return c ? a : b; }

// rules: STN-10
// expect: stone: assuming
int& entry(std::map<int, int>& m, int k) { return m[k]; }

// A call of such a function is a path into its argument.
// rules: STN-10
// expect: stone: assuming
int& first_again(std::vector<int>& v) { return first(v); }

// const T& into a writable reference parameter.
// rules: STN-10
// expect: stone: assuming
const int& first_read(std::vector<int>& v) { return v[0]; }

// rules: STN-11
// expect: stone: assuming
int* find(std::vector<int>& v, int k) {
  for (std::size_t i = 0; i < v.size(); ++i)
    if (v[i] == k) return &v[i];
  return nullptr;
}

// rules: STN-11
// expect: stone: assuming
int* first_or_null(std::vector<int>& v) { return v.empty() ? nullptr : &v[0]; }

// rules: STN-11
// expect: stone
int* x_ptr(Point& p) { return &p.x; }

// The const of a std::unique_ptr is shallow: a writable pointer to its
// object through a const reference would give write access.
struct Cell {
  int value = 0;
};
// rules: STN-11
// expect: not-stone: loans: returns a writable pointer to 'u[*]', which it may only read
Cell* object_of(const std::unique_ptr<Cell>& u) { return u.get(); }

// rules: STN-62
// expect: not-stone: dereferences 'p', which may be null
int null_unchecked(std::vector<int>& v) {
  int* p = first_or_null(v);
  return *p;
}

// rules: STN-10
// expect: not-stone: returns a reference to 'x', which does not outlive the call
int& of_local() {
  int x = 0;
  int& r = x;
  return r;
}

// rules: STN-10
// expect: not-stone: returns a reference to 'v', which does not outlive the call
int& of_value(std::vector<int> v) {
  std::vector<int>& r = v;
  return r[0];
}

// rules: STN-10
// expect: not-stone: returns a reference to 't', which does not outlive the call
int& of_local_vector() {
  std::vector<int> t{1};
  return first(t);
}

// rules: STN-11
// expect: not-stone: loans: returns a loan of 'x', which does not outlive the function
int* pointer_to_local() {
  int x = 0;
  int* p = &x;
  return p;
}

// --- Callers that are safe -----------------------------------------------------

// rules: STN-10
// expect: stone: assuming
int write_through(std::vector<int>& v) {
  first(v) = 5;
  ++first(v);
  return v[0];
}

// rules: STN-10
// expect: stone: assuming
int write_through_local(std::vector<int>& v) {
  int& r = at(v, 1);
  r = 2;
  return r;
}

// The loan ends before the change.
// rules: STN-10, STN-62
// expect: stone: assuming
int change_after(std::vector<int>& v) {
  {
    int& r = first(v);
    r = 2;
  }
  v.push_back(1);
  return v[0];
}

// rules: STN-11
// expect: stone: assuming
int write_found(std::vector<int>& v) {
  int* p = find(v, 3);
  if (p != nullptr) *p = 4;
  return static_cast<int>(v.size());
}

// rules: STN-10
// expect: stone
int move_x(Point& p) {
  x_of(p) += 1;
  return p.x;
}

// rules: STN-10
// expect: stone: assuming
std::size_t count(std::map<int, int>& m) {
  entry(m, 1) = 7;
  return m.size();
}

// Another vector than the one borrowed.
// rules: STN-62
// expect: stone: assuming
int other_vector(std::vector<int>& v, std::vector<int>& w) {
  int& r = first(w);
  v.push_back(1);
  return r;
}

// --- Callers that are rejected -------------------------------------------------

// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]' and is used later
int push_while_borrowed(std::vector<int>& v) {
  int& r = first(v);
  v.push_back(1);
  return r;
}

// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'p' borrows 'v[*]' and is used later
int push_while_pointed(std::vector<int>& v) {
  int* p = find(v, 3);
  v.push_back(1);
  return p != nullptr ? *p : 0;
}

// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]' and is used later
int clear_while_borrowed(std::vector<int>& v) {
  int& r = first(v);
  v.clear();
  return r;
}

// rules: STN-62
// expect: not-stone: loans: changes 'vv' while 'r' borrows 'vv[*][*]' and is used later
int outer_grows(std::vector<std::vector<int>>& vv) {
  int& r = first(vv[0]);
  vv.push_back({});
  return r;
}

// rules: STN-62
// expect: stone: assuming
void grow(std::vector<int>& v, const int& x) { v.push_back(x); }

// rules: STN-62
// expect: not-stone: loans: operands 'v' and 'v[*]' of the call to 'grow' may be the same object and one is changed
void grow_from_borrowed(std::vector<int>& v) {
  int& r = first(v);
  grow(v, r);
}

// The call runs before grow, but its result refers into v, which grow
// changes.
// rules: STN-21, STN-62
// expect: not-stone: loans: operands 'v' and 'v[*]' of the call to 'grow' may be the same object and one is changed
void grow_from_call(std::vector<int>& v) { grow(v, first(v)); }

// Two writable reference parameters: the call is a path to both.
// rules: STN-10
// expect: stone
int pick_and_write(int a, int b) {
  pick(a, b, true) = 9;
  return a + b;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"write_through", [] { std::vector<int> v{1}; return write_through(v) == 6 ? 0 : 1; }},
               {"write_through_local", [] { std::vector<int> v{1, 1}; return write_through_local(v) == 2 ? 0 : 1; }},
               {"change_after", [] { std::vector<int> v{1}; return change_after(v) == 2 ? 0 : 1; }},
               {"write_found", [] { std::vector<int> v{3}; return write_found(v) == 1 && v[0] == 4 ? 0 : 1; }},
               {"move_x", [] { Point p{1, 2}; return move_x(p) == 2 ? 0 : 1; }},
               {"count", [] { std::map<int, int> m; return count(m) == 1 ? 0 : 1; }},
               {"other_vector", [] { std::vector<int> v; std::vector<int> w{7}; return other_vector(v, w) == 7 ? 0 : 1; }},
               {"first_again", [] { std::vector<int> v{4}; return first_again(v) == 4 ? 0 : 1; }},
               {"first_read", [] { std::vector<int> v{4}; return first_read(v) == 4 ? 0 : 1; }},
               {"first_or_null", [] { std::vector<int> v; return first_or_null(v) == nullptr ? 0 : 1; }},
               {"x_ptr", [] { Point p{1, 2}; return *x_ptr(p) == 1 ? 0 : 1; }},
               {"push_while_borrowed", [] { std::vector<int> v{1}; return push_while_borrowed(v) == 1 ? 0 : 1; }},
               {"push_while_pointed", [] { std::vector<int> v{3}; return push_while_pointed(v) == 3 ? 0 : 1; }},
               {"clear_while_borrowed", [] { std::vector<int> v{1}; return clear_while_borrowed(v) == 1 ? 0 : 1; }},
               {"outer_grows", [] { std::vector<std::vector<int>> vv{{1}}; return outer_grows(vv) == 1 ? 0 : 1; }},
               {"grow_from_borrowed", [] { std::vector<int> v{1}; grow_from_borrowed(v); return v.size() == 2 ? 0 : 1; }})
#endif
