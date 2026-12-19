// std-trust: builtin
//
// STN-11, STN-10: a writable result may come from what a parameter holds
// in its loans (a `int*` element of a `const std::vector<int*>&`, the
// elements of a std::span<int> field): const on the parameter makes the
// pointers read-only, not what they point to, and whoever stored them gave
// that access. What a parameter owns stays read-only through a const
// reference, also where the const is shallow (std::unique_ptr).

#include <memory>
#include <span>
#include <vector>

struct Cell {
  int v;
};

struct Window {
  std::span<int> s;
};

struct Owner {
  std::unique_ptr<Cell> p;
};

// --- Allowed ----------------------------------------------------------------

// rules: STN-11
// expect: stone: assuming
int* held(const std::vector<int*>& v) { return v[0]; }

// rules: STN-11
// expect: stone: assuming
int* window_data(const Window& w) { return w.s.data(); }

// rules: STN-10
// expect: stone: assuming
int& window_first(const Window& w) { return w.s[0]; }

// rules: STN-11
// expect: stone: assuming
void write_held(std::vector<int*>& v) {
  int* p = held(v);
  if (p != nullptr) *p = 3;
}

// --- Rejected ---------------------------------------------------------------

// rules: STN-11
// expect: not-stone: loans: returns a writable pointer to 'u[*]', which it may only read
Cell* owned(const std::unique_ptr<Cell>& u) { return u.get(); }

// rules: STN-11
// expect: not-stone: loans: returns a writable pointer to 'o.p[*]', which it may only read
Cell* owned_field(const Owner& o) { return o.p.get(); }

// rules: STN-11
// expect: not-stone: loans: returns a writable pointer to 'v[*][*]', which it may only read
Cell* owned_element(const std::vector<std::unique_ptr<Cell>>& v) { return v[0].get(); }

// rules: STN-21
// expect: stone
void set_both(int& a, int* p) {
  a = 1;
  if (p != nullptr) *p = 2;
}

// rules: STN-11, STN-62
// expect: not-stone: loans: operands 'what 'v' holds[*]' and 'what 'v' holds[*]' of the call to 'set_both' may be the same object and one is changed
void alias_held(const std::vector<int*>& v) {
  int* q = held(v);
  if (q != nullptr) set_both(*q, held(v));
}

// clear() destroys the pointers, not the ints they point to: an int never
// lies in a std::vector<int*> (STN-239).
// rules: STN-11, STN-62, STN-239
// expect: stone: assuming
void clear_then_write(std::vector<int*>& v) {
  int* q = held(v);
  v.clear();
  if (q != nullptr) *q = 1;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"write_held", [] {
                  int x = 0;
                  std::vector<int*> v{&x};
                  write_held(v);
                  return x == 3 ? 0 : 1;
                }},
               {"window_first", [] {
                  std::vector<int> d{5, 6};
                  Window w{std::span<int>(d)};
                  window_first(w) = 7;
                  return d[0] == 7 && *window_data(w) == 7 ? 0 : 1;
                }});
#endif
