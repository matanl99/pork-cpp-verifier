// STN-128 med `#if !PORK_ANALYSIS`: makrot expanderat i villkoret, inte bara
// genom #ifdef/#ifndef/defined() (granskning av ClangFactsSource 2026-12-04, CF1).
int ext(int& a);

// rules: STN-128
// expect: not-stone: calls 'ext', declared in the project, while code is hidden from the analysis with PORK_ANALYSIS
int calls_hidden(int& x) { return ext(x); }

#if !PORK_ANALYSIS
int ext(int& a) {
  a = 2;
  return a;
}
#endif
