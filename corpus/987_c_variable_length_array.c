// pork-args: --silver
//
// STN-254: in C, `size_t n, const T (*a)[n]`, a pointer to an array whose
// length is an earlier parameter: C's form of a span.

#include <assert.h>
#include <stddef.h>
#include <string.h>

// rules: STN-254
// expect: silver: assuming array of variable length of size <= 16; requires non-null 'b'
unsigned char at(size_t n, const unsigned char (*b)[n], size_t i) {
  assert(i < n);
  return (*b)[i];
}

// Silver checks the index against the length.
// rules: STN-254
// expect: stone: not silver (error): array index out of bounds
// expect[esbmc]: stone: not silver (error): dereference failure: array bounds violated
unsigned char at_unchecked(size_t n, const unsigned char (*b)[n], size_t i) {
  return (*b)[i];
}

// rules: STN-254
// expect: silver: assuming array of variable length of size <= 16; requires non-null 'b'
void fill(size_t n, unsigned char (*b)[n], unsigned char v) {
  for (size_t i = 0; i < n; ++i) (*b)[i] = v;
}

// rules: STN-254
// expect: silver: assuming array of variable length of size <= 16; requires non-null 'b'
int signed_length(int n, const int (*b)[n], int i) {
  assert(i >= 0 && i < n);
  return (*b)[i];
}

// The length is the one on entry: changing n later does not change it.
// rules: STN-254
// expect: stone: not silver (error): array index out of bounds
int changed_length(size_t n, const unsigned char (*b)[n]) {
  n = n + 5;
  return (*b)[n - 1];
}

// rules: STN-254
// expect: silver: assuming array of variable length of size <= 16; requires non-null 'b'
unsigned char pass_on(size_t n, const unsigned char (*b)[n]) {
  return at(n, b, 0);
}

// The array has the length the call gives (C11 6.7.6.2p6).
// rules: STN-254
// expect: stone: not silver (error): length of the array 'b' points to is 'n', above 0, on entry to 'at'
unsigned char shorter(size_t n, const unsigned char (*b)[n]) {
  assert(n > 1);
  return at(n - 1, b, 0);
}

// rules: STN-254
// expect: silver
int caller(void) {
  unsigned char a[4] = {1, 2, 3, 4};
  fill(4, &a, 7);
  return at(4, &a, 3);
}

// rules: STN-254
// expect: stone: not silver (error): length of the array 'b' points to is 'n', above 0, on entry to 'at'
int wrong_length(void) {
  unsigned char a[4] = {1, 2, 3, 4};
  return at(5, &a, 3);
}

// rules: STN-254
// expect: silver: assuming array of variable length of size <= 16
size_t length_of(size_t n, const unsigned char (*b)[n]) {
  return n;
}

// A length of 0 is undefined (C11 6.7.6.2p5).
// rules: STN-254
// expect: stone: not silver (error): length of the array 'b' points to is 'n', above 0, on entry to 'length_of'
size_t empty(void) {
  // expect-warning: the initialisation of 'a' has no effect
  unsigned char a[1] = {0};
  return length_of(0, &a);
}

// rules: STN-254, STN-89
// expect: not-stone: loans: passes nullptr, which may be null, to 'at', which dereferences it
unsigned char null_array(void) {
  return at(1, 0, 0);
}

// Stepping to the next array stays rejected.
// rules: STN-254, STN-39
// expect: not-stone: unsupported expression: ArraySubscriptExpr
int next_array(size_t n, const unsigned char (*b)[n]) {
  return (*(b + 1))[0];
}

// Other uses of the pointer are Stone, not translated to C yet.
// rules: STN-254
// expect: stone: not silver (not supported): cannot translate to C: a pointer to an array of variable length used other than as (*a)[k] or an argument (not translated yet)
int is_null(size_t n, const unsigned char (*b)[n]) {
  return b == 0;
}

// sizeof x bytes from a position in an array of bytes.
// rules: STN-254
// expect: silver: assuming array of variable length of size <= 16, memcpy; requires non-null 'buffer'
int extract_int(size_t length, const unsigned char (*buffer)[length], size_t offset) {
  assert(offset <= length && length - offset >= sizeof(int));
  int value;
  memcpy(&value, *buffer + offset, sizeof value);
  return value;
}

// rules: STN-254
// expect: silver: assuming array of variable length of size <= 16, iec559 double, memmove; requires non-null 'buffer'
double extract_double(size_t length, const unsigned char (*buffer)[length], size_t offset) {
  assert(offset <= length && length - offset >= sizeof(double));
  double value;
  memmove(&value, &(*buffer)[offset], sizeof(double));
  return value;
}

// rules: STN-254
// expect: stone: not silver (error): read inside the array
int extract_unchecked(size_t length, const unsigned char (*buffer)[length], size_t offset) {
  int value;
  memcpy(&value, *buffer + offset, sizeof value);
  return value;
}

// rules: STN-254, SLV-11
// expect: stone: not silver (error): reinterpreted bits that are not a bool
_Bool extract_bool(size_t length, const unsigned char (*buffer)[length]) {
  _Bool b;
  memcpy(&b, *buffer, sizeof b);
  return b;
}

// Only an array of bytes.
// rules: STN-254, STN-17
// expect: not-stone: memcpy other than between whole objects
int from_ints(size_t length, const int (*buffer)[length]) {
  int v;
  memcpy(&v, *buffer, sizeof v);
  return v;
}

// rules: STN-254
// expect: silver: assuming memcpy
int use(void) {
  unsigned char a[8] = {1, 2, 3, 4, 5, 6, 7, 8};
  return extract_int(sizeof a, &a, 4);
}

// rules: STN-254
// expect: stone: not silver (error): precondition of 'extract_int'
int use_past_end(void) {
  unsigned char a[8] = {1, 2, 3, 4, 5, 6, 7, 8};
  return extract_int(sizeof a, &a, 5);
}
