struct P { char c; int i; };
int address(P& p) { int* q = &p.i; return *q; }
int direct(P& p) { p.i = 1; return p.i; }
