#define ANALYSIS_MODE PORK_ANALYSIS
// rules: STN-128
// expect: not-stone: PORK_ANALYSIS changes project code at
int expanded(int n) {
#if !ANALYSIS_MODE
  ++n;
#endif
  return n;
}
