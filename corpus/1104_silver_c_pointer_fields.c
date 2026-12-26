// pork-args: --silver
//
// STN-260, SLV-200: a struct of C with an observing pointer field is
// Stone but not Silver yet, as an observing pointer field of a C++ class
// is: the reason names the field.

#include <stddef.h>

struct V { int n; };
struct Ref { const struct V *p; int k; };

// rules: STN-260, SLV-200
// expect: stone: not silver (not supported): cannot translate to C: pointer member 'p' of type const struct V * (not translated yet)
int get(struct Ref r) { return r.p != NULL ? r.p->n / r.k : 0; }

// rules: STN-260, SLV-200
// expect: stone: not silver (not supported): cannot translate to C: pointer member 'p' of type const struct V * (not translated yet)
int k_only(struct Ref r) { return r.k; }
