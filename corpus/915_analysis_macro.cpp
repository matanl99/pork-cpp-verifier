#ifndef PORK_ANALYSIS
#define VALUE 2
#endif
#ifndef VALUE
#define VALUE 1
#endif
// rules: STN-128
// expect: not-stone: PORK_ANALYSIS changes project code at
int from_macro() { return VALUE; }
