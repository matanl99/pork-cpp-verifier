/* The contract of outside (trusted.trust) for the equivalence check's
   self-test: any result at most a. A contract keeps use_outside Silver
   (SLV-21); the C program still only declares outside, so the check sees
   a trusted call. */
#include "pork_contracts.h"
unsigned int nondet_uint(void);
unsigned int outside__unsigned_int(unsigned int a)
{
  unsigned int r = nondet_uint();
  __CPROVER_assume(r <= a);
  return r;
}
