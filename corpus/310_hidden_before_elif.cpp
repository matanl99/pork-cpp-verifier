// Ett block före `#elif defined(PORK_ANALYSIS)` döljs av sitt eget villkor
// (`#if 0`), inte av PORK_ANALYSIS: ingen STN-128-avvisning.
int ext(int& a);

// rules: STN-128
// expect: stone: assuming ext
int calls_ext(int& x) { return ext(x); }

#if 0
int unused(int a) { return a; }
#elif defined(PORK_ANALYSIS)
// rules: STN-128
// expect: stone
int seen(const int a) { return a; }
#endif
