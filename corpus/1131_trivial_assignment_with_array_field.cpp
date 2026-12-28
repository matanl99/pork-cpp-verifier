// STN-17: an implicit trivial copy or move assignment copies the object
// representation ([class.copy.assign]/12). For a class with an array
// field clang's implicit operator= copies the array with
// __builtin_memcpy; that is the assignment itself, not a call of its own,
// so `*out = A{}` writes the whole out parameter as for a class without an
// array (and as `*out = (struct A){0}` in C).

struct A {
  int d[4];
  int n;
};

// rules: STN-17
// expect: stone: requires non-null 'out'
void clear_through_pointer(A* out) { *out = A{}; }

// rules: STN-17
// expect: stone
void clear_through_reference(A& out) { out = A{}; }

// The caller's variable has every field after the call.
// rules: STN-17
// expect: stone
int read_after_clear() {
  A a;
  clear_through_pointer(&a);
  return a.n + a.d[1];
}

// rules: STN-17
// expect: stone
int copy_into_local(const A& x) {
  A b{};
  int before = b.n;
  b = x;
  return b.d[0] + before;
}

struct Outer {
  A a;
  int k;
};

// rules: STN-17
// expect: stone
int nested_copy(const Outer& x) {
  Outer y{};
  int before = y.k;
  y = x;
  return y.a.n + before;
}

// Reading a source that has no value stays refused.
// rules: STN-17
// expect: not-stone: local variable 'a' is not initialized
int copy_of_uninitialized() {
  A a;
  A b{};
  b = a;
  return b.d[0];
}
