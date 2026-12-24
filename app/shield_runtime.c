/* The C library functions a Shield product may need without a C library:
 * clang calls memcpy and memset for struct copies and zeroing, and
 * <assert.h> calls __assert_fail. Built freestanding, so that no loop here
 * becomes a call of these functions; the builder checks the linked product
 * for that. shield_runtime_proof.c proves each body against the C
 * standard's meaning for every length, with the loop invariants below
 * (empty for the compiler). */
#include <stddef.h>
#include <stdint.h>

#ifdef PORK_RT_PROOF
#define PORK_RT_LOOP(...) __VA_ARGS__
#else
#define PORK_RT_LOOP(...)
#endif

void *memcpy(void *restrict d, const void *restrict s, size_t n) {
  unsigned char *o = d;
  const unsigned char *i = s;
  for (size_t k = 0; k < n; ++k)
    PORK_RT_LOOP(__CPROVER_assigns(k, __CPROVER_object_upto(o, n))
                 __CPROVER_loop_invariant(k <= n && (pork_j < k ==> o[pork_j] == pork_v))
                 __CPROVER_decreases(n - k))
    {
      o[k] = i[k];
    }
  return d;
}

void *memmove(void *d, const void *s, size_t n) {
  unsigned char *o = d;
  const unsigned char *i = s;
  if ((uintptr_t)o < (uintptr_t)i) {
    for (size_t k = 0; k < n; ++k)
      PORK_RT_LOOP(__CPROVER_assigns(k, __CPROVER_object_upto(o, n))
                   __CPROVER_loop_invariant(k <= n && (pork_j < k ==> o[pork_j] == pork_v) &&
                                            (pork_j >= k && pork_j < n ==> i[pork_j] == pork_v))
                   __CPROVER_decreases(n - k))
      {
        o[k] = i[k];
      }
  } else {
    for (size_t k = n; k > 0; --k)
      PORK_RT_LOOP(__CPROVER_assigns(k, __CPROVER_object_upto(o, n))
                   __CPROVER_loop_invariant(k <= n && (pork_j >= k && pork_j < n ==> o[pork_j] == pork_v) &&
                                            (pork_j < k ==> i[pork_j] == pork_v))
                   __CPROVER_decreases(k))
      {
        o[k - 1] = i[k - 1];
      }
  }
  return d;
}

void *memset(void *d, int c, size_t n) {
  unsigned char *o = d;
  for (size_t k = 0; k < n; ++k)
    PORK_RT_LOOP(__CPROVER_assigns(k, __CPROVER_object_upto(o, n))
                 __CPROVER_loop_invariant(k <= n && (pork_j < k ==> o[pork_j] == (unsigned char)c))
                 __CPROVER_decreases(n - k))
    {
      o[k] = (unsigned char)c;
    }
  return d;
}

/* A failed assertion stops the program: the proofs show it is not reached. */
_Noreturn void __assert_fail(const char *assertion, const char *file, unsigned int line, const char *function) {
  (void)assertion;
  (void)file;
  (void)line;
  (void)function;
  __builtin_trap();
}
