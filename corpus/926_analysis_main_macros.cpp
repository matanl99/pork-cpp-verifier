// A block hidden from the analysis that encloses only main may define
// macros inside main, also in nested conditionals, when nothing after the
// block uses them.
#include <cstring>

// rules: STN-128
// expect: stone
int twice(int x) { return x * 2; }

#if !defined(PORK_ANALYSIS) && !defined(PORK_RUN)
int main(int argc, char** argv) {
#if defined(VERBOSE)
#define ARG 2
#else
#define ARG 1
#endif
#define CASE(n) if (argc > 1 && !std::strcmp(argv[1], #n)) return n(ARG);
  CASE(twice)
  return 0;
}
#endif
