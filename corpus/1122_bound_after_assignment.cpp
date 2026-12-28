// A scalar local without initializer may be bound to a reference where it
// is assigned on every path (STN-17): by `=`, by a memset of the whole, or
// as an out argument whose callee writes it. Before that, or where only
// some paths assign it, the binding is refused: clang's analysis of
// uninitialized values stops following the variable at the binding.
// std-trust: builtin
#include <cstring>

// rules: STN-12
// expect: stone
int read(const int& v) { return v; }

// rules: STN-17
// expect: stone
void put(int& out) { out = 7; }

// rules: STN-17
// expect: stone: requires non-null 'out'
void put_through(int* out) { *out = 7; }

// rules: STN-17
// expect: stone
int after_out_reference() {
  int x;
  put(x);
  return read(x);
}

// rules: STN-17
// expect: stone
int after_out_pointer() {
  int x;
  put_through(&x);
  const int& r = x;
  return r;
}

// rules: STN-17
// expect: stone: assuming std::memset
int after_memset() {
  int x;
  std::memset(&x, 0, sizeof x);
  return read(x);
}

// rules: STN-17
// expect: stone
int after_both_branches(bool c) {
  int x;
  if (c)
    x = 1;
  else
    x = 2;
  return read(x);
}

// rules: STN-17
// expect: stone
int write_through_after(bool c) {
  int x;
  x = 0;
  int& r = x;
  if (c) r = 3;
  return x;
}

// --- Still rejected ---

// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is bound to a reference
int before_assignment() {
  int x;
  int& r = x;
  r = 1;
  return x;
}

// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is bound to a reference
int on_one_path(bool c) {
  int x;
  if (c) x = 1;
  return read(x);
}

// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is bound to a reference
int in_a_loop(int n) {
  int x;
  for (int i = 0; i < n; ++i) x = i;
  return read(x);
}

// rules: STN-17, STN-40
// expect: not-stone: local variable 'x' without initializer is captured by a lambda
int captured_after_assignment() {
  int x;
  x = 1;
  auto f = [&x] { return x; };
  return f();
}
