// rules: STN-128
// expect: not-stone: PORK_ANALYSIS changes project code at
int alternative(int n) {
#if 0
  return 7;
#elif defined(PORK_ANALYSIS)
  return 1;
#else
  return n;
#endif
}
