// pork-args: --silver
//
// STN-255: memcpy, memset and memmove into an array of variable length of
// bytes (STN-254).

#include <assert.h>
#include <stddef.h>
#include <string.h>

// rules: STN-255, STN-254
// expect: silver: assuming array of variable length of size <= 16, memcpy; requires non-null 'b'
void put(size_t n, unsigned char (*b)[n], size_t k, int x) {
  assert(k <= n && n - k >= sizeof x);
  memcpy(*b + k, &x, sizeof x);
}

// rules: STN-255, STN-254
// expect: stone: not silver (error): bytes inside the buffer
void put_unchecked(size_t n, unsigned char (*b)[n], size_t k, int x) {
  memcpy(*b + k, &x, sizeof x);
}

// rules: STN-255, STN-254
// expect: silver: assuming array of variable length of size <= 16, memset; requires non-null 'b'
void zero(size_t n, unsigned char (*b)[n]) {
  memset(*b, 0, n);
}

// rules: STN-255, STN-254
// expect: silver: assuming array of variable length of size <= 16, memmove; requires non-null 'b'
void shift_left(size_t n, unsigned char (*b)[n]) {
  memmove(*b, &(*b)[1], n - 1);
}

// rules: STN-255, STN-254
// expect: silver: assuming memcpy, memmove, memset
int caller(void) {
  unsigned char a[8] = {0};
  put(8, &a, 4, 7);
  zero(8, &a);
  shift_left(8, &a);
  return a[0];
}

// The elements are const.
// rules: STN-255
// expect: not-stone: memcpy into 'b', whose elements are const
void put_const(size_t n, const unsigned char (*b)[n], int x) {
  memcpy(*b, &x, sizeof x);
}

// rules: STN-255, STN-254
// expect: silver: assuming array of variable length of size <= 16, memcpy; requires non-null 'to', 'from'
void copy_into(size_t n, unsigned char (*to)[n], const unsigned char (*from)[n]) {
  memcpy(*to, *from, n);
}

// One array as both buffers: the call writes through one of them.
// rules: STN-255, STN-254
// expect: not-stone: may be the same object and one is changed
void same_array(void) {
  unsigned char a[4] = {0};
  copy_into(4, &a, &a);
}
