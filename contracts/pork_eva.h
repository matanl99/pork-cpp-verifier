/* pork: CBMC:s inbyggda funktioner mappade till Frama-C/Eva (EvaProver).
 *
 * __CPROVER_assert(c, m) blir ett anrop till en funktion utan kropp med
 * förvillkoret c != 0: Eva kontrollerar förvillkoret vid varje anrop, så
 * varje assert blir en egen egenskap med egen status. __CPROVER_assume(c)
 * avbryter körningen när c är falskt: Eva fortsätter bara med de tillstånd
 * där c håller. Nondet-funktionerna får sin spec av EvaProver (godtyckligt
 * värde av typen). */
#include <math.h>
#include <stdlib.h>
/*@ requires pork_check: c != 0;
    assigns \nothing; */
void pork_eva_check(int c);
#define __CPROVER_assert(c, msg) pork_eva_check(!!(c))
/* A check of the model's limit: the check alone here (pork assumes it too for the provers). */
#define PORK_LIMIT(c, m) __CPROVER_assert((c), (m))
/* A check inside an assumed postcondition: assumed, as an expression. */
#define PORK_ASSUMED(c, m) ((c) ? (void)0 : abort())
#define __CPROVER_assume(c) \
  do {                      \
    if (!(c)) abort();      \
  } while (0)
#define __CPROVER_isnanf(x) isnan(x)
#define __CPROVER_isinff(x) isinf(x)
#define __CPROVER_isnand(x) isnan(x)
#define __CPROVER_isinfd(x) isinf(x)
#define __CPROVER_isnanld(x) isnan(x)
#define __CPROVER_isinfld(x) isinf(x)

/* Kontraktens nondet-funktioner (pork_contracts.h): godtyckligt värde. Saknas
 * en spec ger Eva en egen och varnar; EvaProver räknar det som en saknad kropp. */
/*@ assigns \result \from \nothing; */ float nondet_float(void);
/*@ assigns \result \from \nothing; */ double nondet_double(void);
/* PORK_NONDET_FINITE_F/D (pork_contracts.h): a finite value, which the
 * contract assumes right after; Eva would otherwise stop at a non-finite one. */
/*@ ensures \is_finite(\result); assigns \result \from \nothing; */ float pork_nondet_finite_float(void);
/*@ ensures \is_finite(\result); assigns \result \from \nothing; */ double pork_nondet_finite_double(void);
#define PORK_NONDET_FINITE_F() pork_nondet_finite_float()
#define PORK_NONDET_FINITE_D() pork_nondet_finite_double()
/*@ assigns \result \from \nothing; */ int nondet_int(void);
/*@ assigns \result \from \nothing; */ long nondet_long(void);
/*@ assigns \result \from \nothing; */ unsigned long nondet_ulong(void);
