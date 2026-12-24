/* Proofs of shield_runtime.c for every length n (cbmc with loop contracts,
 * goto-instrument --dfcc). pork_j is an arbitrary index and pork_v the
 * value at it before the call: what holds for them holds for every index
 * and value. Each function's contract is the C standard's meaning
 * (C11 7.24.2.1, 7.24.2.2, 7.24.6.1): the bytes after the call, the bytes
 * outside [d, d + n) unchanged (assigns), and the value returned. */
#include <stddef.h>
#include <stdlib.h>

size_t pork_j;
unsigned char pork_v;

void *memcpy(void *restrict d, const void *restrict s, size_t n)
  __CPROVER_requires(__CPROVER_is_fresh(d, n) && __CPROVER_is_fresh(s, n))
  __CPROVER_requires(pork_j < n ==> ((const unsigned char *)s)[pork_j] == pork_v)
  __CPROVER_assigns(__CPROVER_object_upto(d, n))
  __CPROVER_ensures(__CPROVER_return_value == d)
  __CPROVER_ensures(pork_j < n ==> ((unsigned char *)d)[pork_j] == pork_v);

void *memmove(void *d, const void *s, size_t n)
  __CPROVER_requires(__CPROVER_rw_ok(d, n) && __CPROVER_r_ok(s, n))
  __CPROVER_requires(pork_j < n ==> ((const unsigned char *)s)[pork_j] == pork_v)
  __CPROVER_assigns(__CPROVER_object_upto(d, n))
  __CPROVER_ensures(__CPROVER_return_value == d)
  __CPROVER_ensures(pork_j < n ==> ((unsigned char *)d)[pork_j] == pork_v);

void *memset(void *d, int c, size_t n)
  __CPROVER_requires(__CPROVER_is_fresh(d, n))
  __CPROVER_assigns(__CPROVER_object_upto(d, n))
  __CPROVER_ensures(__CPROVER_return_value == d)
  __CPROVER_ensures(pork_j < n ==> ((unsigned char *)d)[pork_j] == (unsigned char)c);

/* The chain (app/contract_proof.py) defines PORK_RT_PROOF, so that the
 * loop contracts of the source are seen. */
#include "shield_runtime.c"

/* The buffers: separate objects, or one object (memmove only: memcpy
 * requires that they do not overlap). Sizes and offsets are arbitrary. */
static unsigned char *buffer(size_t size) {
  unsigned char *b = malloc(size);
  __CPROVER_assume(b != NULL);
  return b;
}

void pork_proof_memcpy(void) {
  void *d;
  const void *s;
  size_t n;
  memcpy(d, s, n);
}

void pork_proof_memmove(void) {
  size_t n, m, x, y;
  _Bool same;
  if (same) {
    __CPROVER_assume(x <= m && n <= m - x && y <= m && n <= m - y);
    unsigned char *b = buffer(m);
    memmove(b + x, b + y, n);
  } else {
    memmove(buffer(n), buffer(n), n);
  }
}

void pork_proof_memset(void) {
  void *d;
  int c;
  size_t n;
  memset(d, c, n);
}

/* The entry: goto-cc -DPORK_PROOF=pork_proof_memcpy and so on. */
int main(void) {
  PORK_PROOF();
  return 0;
}
