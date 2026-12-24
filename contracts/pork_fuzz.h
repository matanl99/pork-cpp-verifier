/* pork: CBMC:s inbyggda funktioner för en konkret körning (slumpkörning av
 * nåbarhetsprogram, SLV-88).
 *
 * __CPROVER_assert(c, m): en markör "pork: reached ..." noteras när den nås
 * (villkoret är alltid 0 där). Andra kontroller ignoreras: nåbarheten frågar
 * bara om markörerna nås, och beviset avgör körtidsfelen.
 * __CPROVER_assume(c): när c inte håller kastas indatat och körningen börjar
 * om (pork_fz_reject hoppar tillbaka till körslingan).
 * Nondet-funktionerna skrivs per program av fuzz_reach.py. */
#ifndef PORK_FUZZ_H
#define PORK_FUZZ_H
#include <math.h>

void pork_fz_assert(int c, const char* msg);
void pork_fz_reject(void);

#define __CPROVER_assert(c, msg) pork_fz_assert(!!(c), msg)
/* A check of the model's limit: the check alone here (pork assumes it too for the provers). */
#define PORK_LIMIT(c, m) __CPROVER_assert((c), (m))
/* A check inside an assumed postcondition: assumed, as an expression. */
#define PORK_ASSUMED(c, m) ((c) ? (void)0 : pork_fz_reject())
/* An expression, as in CBMC: the translation also assumes inside comma expressions. */
#define __CPROVER_assume(c) ((c) ? (void)0 : pork_fz_reject())
#define __CPROVER_input(label, ...) ((void)(__VA_ARGS__))
#define __CPROVER_isnanf(x) isnan(x)
#define __CPROVER_isinff(x) isinf(x)
#define __CPROVER_isnand(x) isnan(x)
#define __CPROVER_isinfd(x) isinf(x)
#define __CPROVER_isnanld(x) isnan(x)
#define __CPROVER_isinfld(x) isinf(x)

/* Slumpkällan för nondet-funktionerna. */
void pork_fz_fill(void* p, unsigned long n);
double pork_fz_double(void);
#endif
