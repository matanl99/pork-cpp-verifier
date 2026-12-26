// STN-2: Stone checks a struct as a value type only in C++ so far. A struct
// or union of C is no value type, and the reason says so instead of naming
// the type alone. The same functions as C++ are Stone.

struct pt { int x; int y; };
union num { int i; float f; };

// rules: STN-2
// expect: not-stone: return type struct pt (a struct in C: Stone checks a struct as a value type (STN-2) only in C++ so far)
struct pt origin(void) {
  struct pt p = {0, 0};
  return p;
}

// rules: STN-2
// expect: not-stone: parameter 'p' has type const struct pt * (a struct in C: Stone checks a struct as a value type (STN-2) only in C++ so far)
int first(const struct pt *p) { return p->x; }

// rules: STN-2
// expect: not-stone: return type union num (num is a union)
union num as_num(int k) {
  union num n;
  n.i = k;
  return n;
}
