// STN-128 med `#elifndef PORK_ANALYSIS` (CF2).
int ext(int& a);

// rules: STN-128
// expect: not-stone: calls 'ext', declared in the project, while code is hidden from the analysis with PORK_ANALYSIS
int calls_hidden(int& x) { return ext(x); }

#ifdef NEVER_DEFINED
#elifndef PORK_ANALYSIS
int ext(int& a) {
  a = 2;
  return a;
}
#endif
