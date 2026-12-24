/* DIA-7: a pointer the function requires non-null is compared as T&. */
#define EQUIVALENT(ref) __attribute__((annotate("pork::equivalent", ref)))

void set_to(unsigned char *t, unsigned char v) { *t = v; }
EQUIVALENT(set_to) void set_same(unsigned char *t, unsigned char v) { *t = (unsigned char)(v ^ 0u); }
EQUIVALENT(set_to) void set_off(unsigned char *t, unsigned char v) { *t = v == 7 ? 8 : v; }

void keep(unsigned char *t, unsigned char v) { (void)v; *t = *t; }
EQUIVALENT(keep) void overwrite(unsigned char *t, unsigned char v) { *t = v; }

/* Reads *t as an input. */
void add_to(int *t, int v) { *t = *t / 2 + v % 8; }
EQUIVALENT(add_to) void add_same(int *t, int v) { *t = (*t >> 1) + (*t < 0 && (*t & 1)) + v % 8; }

/* Does not dereference t, so it does not require it non-null. */
EQUIVALENT(set_to) void ignores(unsigned char *t, unsigned char v) { (void)t; (void)v; }

/* Two places that may be the same object. */
void two(unsigned char *a, unsigned char *b) { *a = 1; *b = 2; }
EQUIVALENT(two) void two_swapped(unsigned char *a, unsigned char *b) { *b = 2; *a = 1; }
