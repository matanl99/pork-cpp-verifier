// A hidden block that undefines a macro defined before it changes the
// code after the block.
#define SCALE 3

// rules: STN-128
// expect: not-stone: PORK_ANALYSIS changes project code at
int scale(int x) { return x * SCALE; }

#if !defined(PORK_ANALYSIS)
int main() {
#undef SCALE
  return scale(1);
}
#endif
