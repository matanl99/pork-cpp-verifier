// STN-17 in C: only assignment to the pointer gives it a value.

// rules: STN-17
// expect: stone
int pick(int c) {
  int a = 1, b = 2;
  int *p;
  if (c) p = &a;
  else p = &b;
  return *p;
}

// rules: STN-17
// expect: not-stone: local variable 'p' may be read before it is assigned
int zero_iterations(int n) {
  int a = 3;
  int *p;
  while (n > 0) {
    p = &a;
    --n;
  }
  return *p;
}

void use_address(int **out);

// rules: STN-17
// expect: not-stone: takes the address of local variable 'p' without initializer before it is assigned
int early_address(void) {
  int *p;
  use_address(&p);
  return *p;
}

// rules: STN-17
// expect: not-stone: local variable 'p' may be read before it is assigned
int read_before_assignment(void) {
  int a = 4;
  int *p;
  int value = *p;
  p = &a;
  return value;
}

// rules: STN-17, STN-39
// expect: not-stone: loans: dereferences 'p', which may be null
int nullable(int c) {
  int a = 1;
  int *p;
  if (c) p = &a;
  else p = 0;
  return *p;
}

// rules: STN-17, STN-39
// expect: stone
int checked(int c) {
  int a = 1;
  int *p;
  if (c) p = &a;
  else p = 0;
  if (p) return *p;
  return 0;
}
