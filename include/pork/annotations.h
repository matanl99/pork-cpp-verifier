/* Annotations for pork in C (C11 or C23). Include this in the code to be
 * analysed; C++ code includes <pork/annotations.hpp>, which this header
 * includes when compiled as C++. Every annotation is described in
 * docs/reference.md.
 *
 *   int half(int a) {
 *     PORK_PRE(a >= 0);              // precondition (as SPARK Pre)
 *     return a / 2;
 *   }
 *
 *   unsigned spec(unsigned x, unsigned k);
 *   PORK_EQUIVALENT(spec) unsigned fast(unsigned x, unsigned k);  // Diamond
 *
 *   for (int i = 0; i < n; ++i) {
 *     PORK_LOOP_INVARIANT(i >= 0);   // Silver (SLV-125)
 *     ...
 *   }
 *
 * PORK_STONE and PORK_TRUSTED mark a function as for C++.
 *
 * Not in C: PORK_POST, PORK_OLD, PORK_UNCHANGED, PORK_DEPENDS and
 * PORK_INVARIANT, whose C++ forms need lambdas, templates or member
 * functions. A postcondition in C is a reference function with
 * PORK_EQUIVALENT (docs/diamond.md).
 *
 * Other compilers than clang see empty attribute macros, and PORK_PRE and
 * PORK_LOOP_INVARIANT check the condition's type without evaluating it. */
#ifndef PORK_ANNOTATIONS_H
#define PORK_ANNOTATIONS_H

#if defined(__cplusplus)
#include "annotations.hpp"
#else

#if defined(__clang__)
#define PORK_DETAIL_ANNOTATE(...) __attribute__((annotate(__VA_ARGS__)))
#else
#define PORK_DETAIL_ANNOTATE(...)
#endif

#define PORK_STONE PORK_DETAIL_ANNOTATE("pork::stone")
#define PORK_TRUSTED PORK_DETAIL_ANNOTATE("pork::trusted")

#if defined(PORK_ANALYSIS)
PORK_DETAIL_ANNOTATE("pork::pre") static inline void pork_detail_pre(_Bool c) { (void)c; }
PORK_DETAIL_ANNOTATE("pork::loop_invariant") static inline void pork_detail_loop_invariant(_Bool c) { (void)c; }
#define PORK_PRE(...) pork_detail_pre(__VA_ARGS__)
PORK_DETAIL_ANNOTATE("pork::active") static inline _Bool pork_detail_active(int m, ...) { (void)m; return 1; }
#define PORK_LOOP_INVARIANT(...) pork_detail_loop_invariant(__VA_ARGS__)
/* Silver (SLV-254): m is the active member of the scalar union u. */
#define PORK_ACTIVE(...) pork_detail_active(0, (__VA_ARGS__))
#define PORK_EQUIVALENT(reference) PORK_DETAIL_ANNOTATE("pork::equivalent", reference)
#else
#define PORK_PRE(...) ((void)sizeof((__VA_ARGS__) ? 1 : 0))
#define PORK_LOOP_INVARIANT(...) ((void)sizeof((__VA_ARGS__) ? 1 : 0))
/* Only a contract: in the program it is true (the member is not read). */
#define PORK_ACTIVE(...) ((void)sizeof(__VA_ARGS__), 1)
#define PORK_EQUIVALENT(reference)
#endif

#endif /* __cplusplus */
#endif /* PORK_ANNOTATIONS_H */
