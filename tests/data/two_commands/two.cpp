int g = 0;
#ifdef BAD
int f(const int x) { g = x; return x; }
#else
int f(const int x) { return x; }
#endif
