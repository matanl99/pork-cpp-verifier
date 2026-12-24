/* C converts a pointer to const into a pointer to non-const implicitly,
   with a warning only (C11 6.5.16.1). A write through the result to a const
   object is undefined (6.7.3p6), and a compiler may keep the old value: the
   conversion is rejected as a cast that removes const is (STN-19). */

// rules: STN-19
// expect: not-stone: implicit conversion removes const
int write_constant(void) {
  const int c = 1;
  int* w = &c;
  *w = 9;
  return c;
}

// rules: STN-19
// expect: not-stone: implicit conversion removes const
int read_through(const int* a) {
  int* w = a;
  return *w;
}

// rules: STN-19
// expect: stone: requires non-null 'p'
void set_one(int* p) { *p = 1; }

// rules: STN-19
// expect: not-stone: implicit conversion removes const
int pass_constant(void) {
  const int c = 1;
  set_one(&c);
  return c;
}

// rules: STN-19
// expect: not-stone: implicit conversion removes const
int* drop_in_return(const int* p) { return p; }

// Adding const is a conversion C and C++ both allow.
// rules: STN-19
// expect: stone
int add_const(void) {
  int c = 1;
  const int* r = &c;
  return *r;
}
