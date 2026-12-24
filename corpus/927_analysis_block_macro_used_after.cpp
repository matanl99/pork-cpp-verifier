// A macro defined inside a hidden block stays defined after it, so a later
// test of it sees another value in the build than in the analysis.

// rules: STN-128
// expect: not-stone: PORK_ANALYSIS changes project code at
int twice(int x) { return x * 2; }

#if !defined(PORK_ANALYSIS)
int main() {
#define LIMIT 2
  return twice(LIMIT);
}
#endif

#ifndef LIMIT
#define LIMIT 1
#endif
// rules: STN-128
// expect: not-stone: PORK_ANALYSIS changes project code at
int limit() { return LIMIT; }
