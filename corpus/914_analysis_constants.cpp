#ifdef PORK_ANALYSIS
constexpr int limit = 1;
#else
constexpr int limit = 0;
#endif
// rules: STN-128
// expect: not-stone: PORK_ANALYSIS changes project code at
int from_constant(int n) { return n / limit; }
