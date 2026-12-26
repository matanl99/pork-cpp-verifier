// STN-260: a struct of C whose fields are value types is a value type, as
// a struct is in C++ (STN-2); a union of C is not, and the reason names it.

struct pt { int x; int y; };
union num { int i; float f; };

// rules: STN-260
// expect: stone
struct pt origin(void) {
  struct pt p = {0, 0};
  return p;
}

// rules: STN-260, STN-12
// expect: stone: requires non-null 'p'
int first(const struct pt *p) { return p->x; }

// rules: STN-260
// expect: not-stone: return type union num (num is a union)
union num as_num(int k) {
  union num n;
  n.i = k;
  return n;
}
