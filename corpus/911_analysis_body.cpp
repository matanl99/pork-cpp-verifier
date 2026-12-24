// rules: STN-128
// expect: not-stone: PORK_ANALYSIS changes project code at
int div(int a, int b) {
#ifndef PORK_ANALYSIS
  return a / b;
#else
  return b == 0 ? 0 : a / (b == -1 ? 1 : b);
#endif
}
// rules: STN-128
// expect: not-stone: PORK_ANALYSIS changes project code at
int main() { return div(1, 0); }
