// STN-18. GNU C++ headers define NULL as __null. Also spell it directly
// so the cast is exercised even when the header uses a different macro.
#include <cstddef>

// rules: STN-18
// expect: stone
bool equal(const int* p) { return p == NULL; }

// rules: STN-18
// expect: stone
bool reversed(const int* p) { return (__null) != p; }

// rules: STN-18
// expect: stone
bool modern(const int* p) { return p == nullptr; }

// rules: STN-18
// expect: stone
int checked(const int* p) {
  if (p == NULL) return 0;
  return *p;
}

// rules: STN-18
// expect: not-stone: loans: dereferences 'q', which may be null
int bad_local() {
  const int* q = NULL;
  return *q;
}

// rules: STN-18
// expect: not-stone: unsupported expression: GNUNullExpr
long numeric() { return __null; }
