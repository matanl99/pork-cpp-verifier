// STN-17: plain local pointers can acquire their first loans by assignment.

// rules: STN-17
// expect: stone
int pick(bool left) {
  int a = 1, b = 2;
  int* p;
  if (left) p = &a;
  else p = &b;
  return *p;
}

// rules: STN-17
// expect: stone
int assign_in_loop(unsigned n) {
  int a = 3;
  const int* p;
  do {
    p = &a;
    if (n > 0) --n;
  } while (n > 0);
  return *p;
}

// rules: STN-17
// expect: not-stone: local variable 'p' may be read before it is assigned
int missing_branch(bool take) {
  int a = 1;
  int* p;
  if (take) p = &a;
  return *p;
}

// rules: STN-17
// expect: not-stone: local variable 'p' may be read before it is assigned
void write_through_unassigned() {
  int* p;
  *p = 4;
}

// rules: STN-17
// expect: not-stone: local variable 'alias' has type int *const &
int early_binding() {
  int* p;
  int* const& alias = p;
  return *alias;
}

// rules: STN-17, STN-39
// expect: not-stone: loans: dereferences 'p', which may be null
int nullable(bool take) {
  int a = 3;
  int* p;
  if (take) p = &a;
  else p = nullptr;
  return *p;
}

// Both branches contribute loans, even though p started with none.
// rules: STN-17, STN-39
// expect: not-stone: loans: returns a loan of 'local', which does not outlive the function
const int* escaping(bool take, const int* other) {
  int local = 3;
  const int* p;
  if (take) p = &local;
  else p = other;
  return p;
}

// A null test reads the pointer even without dereferencing it.
// rules: STN-17
// expect: not-stone: local variable 'p' may be read before it is assigned
bool test_before_assignment(bool take) {
  int a = 1;
  int* p;
  if (take) p = &a;
  bool seen = p != nullptr;
  p = &a;
  return seen;
}

// rules: STN-17, STN-40
// expect: not-stone: local variable 'p' without initializer is captured by a lambda
int capture() {
  int a = 1;
  int* p;
  p = &a;
  auto f = [p] { return *p; };
  return f();
}

// The first visit can read p. A write on the back edge cannot help.
// rules: STN-17
// expect: not-stone: local variable 'p' may be read before it is assigned
bool first_iteration(unsigned n) {
  int a = 1;
  int* p;
  do {
    if (n > 0) p = &a;
    if (n == 0) return p != nullptr;
    --n;
  } while (n > 0);
  return false;
}
