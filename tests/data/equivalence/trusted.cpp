// The equivalence check's self-test: outside is trusted (trusted.trust) with no
// body, and the C program calls it through a macro of its own name; the C
// version of use_outside is an abstraction and is not compared.
unsigned outside(unsigned a);

unsigned use_outside(unsigned a) { return outside(a) / 2u; }
