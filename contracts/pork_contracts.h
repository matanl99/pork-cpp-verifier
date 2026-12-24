#pragma once

// Hjälpmedel för kontraktsfiler (contracts/std.c och egna via --contracts):
//
//   #include "pork_contracts.h"
//   double round__double(double x) {
//     double r = nondet_double();
//     __CPROVER_assume(PORK_FINITE_D(r) && r - x <= 0.5 && x - r <= 0.5);
//     return r;
//   }
//
// pork lägger till katalogen som include-sökväg för bevisaren.

#define PORK_FINITE_F(x) (!__CPROVER_isnanf(x) && !__CPROVER_isinff(x))
#define PORK_FINITE_D(x) (!__CPROVER_isnand(x) && !__CPROVER_isinfd(x))

float nondet_float(void);
double nondet_double(void);
// A value the contract assumes finite right after taking it: to CBMC (and the
// fuzzer) the same as nondet_float()/nondet_double(); Eva (pork_eva.h) is told
// it is finite, so it does not stop at a non-finite value before the
// assumption. Only where the next statement assumes PORK_FINITE_F/D of it.
#ifndef PORK_NONDET_FINITE_F
#define PORK_NONDET_FINITE_F() nondet_float()
#define PORK_NONDET_FINITE_D() nondet_double()
#endif
int nondet_int(void);
long nondet_long(void);
unsigned long nondet_ulong(void);
