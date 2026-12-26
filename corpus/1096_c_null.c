// pork-args: --silver
//
// STN-18: in C, NULL is `((void*)0)`. Compared with a pointer, returned or
// used as an initializer it is the null pointer, as `0` is; any other
// conversion from void* stays rejected.

#include <stddef.h>

// rules: STN-18
// expect: silver
int is_set(const int *p) { return p != NULL; }

// rules: STN-18
// expect: silver
int is_unset(const int *p) { return NULL == p; }

// rules: STN-18
// expect: silver
const int *nothing(void) { return NULL; }

// rules: STN-18
// expect: silver
int read_or(const int *p, int d) { return p != NULL ? *p : d; }

// rules: STN-18
// expect: silver
int chosen(const int *p, int c) {
  const int *q = c ? p : NULL;
  if (q == NULL) return 0;
  return *q;
}

// rules: STN-18
// expect: not-stone: loans: dereferences 'p', which may be null (line 37)
int read_null(void) {
  const int *p = NULL;
  return *p;
}

void *some_pointer(void);

// rules: STN-18
// expect: not-stone: unsupported cast: BitCast
int from_void(void) {
  const int *p = some_pointer();
  return p != NULL;
}
