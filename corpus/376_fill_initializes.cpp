// P-30 c (STN-17, STN-75): std::fill över hela arrayen och std::ranges::fill
// på arrayen skriver varje element utan att läsa dem (`fills` i
// summaries/std.txt, [alg.fill]). En lokal array utan initierare är då
// skriven. Med std-headers: körningsoraklet kör bara ASan här; MSan-provet
// står i tests/check_summaries.py (summaries_runtime).

#include <algorithm>
#include <iterator>

// rules: STN-17, STN-75
// expect: stone: assuming std::begin, std::end, std::fill
void fill_param(int (&a)[3], int v) { std::fill(std::begin(a), std::end(a), v); }

// --- godtas

// rules: STN-17, STN-75
// expect: stone: assuming std::begin, std::end, std::fill
int fill_whole(int v) {
  int a[4];
  std::fill(std::begin(a), std::end(a), v);
  return a[3];
}
// rules: STN-17, STN-75
// expect: stone: assuming std::ranges::fill
int ranges_fill_whole(int v) {
  int a[4];
  std::ranges::fill(a, v);
  return a[0] + a[3];
}
// rules: STN-17, STN-75
// expect: stone: assuming std::begin, std::end, std::fill
int out_array(int v) {
  int a[3];
  fill_param(a, v);
  return a[2];
}

// --- underkänns

// Värdet läser arrayen innan den är skriven.
// rules: STN-17, STN-75
// expect: not-stone: local variable 'a' is not initialized: the function reads 'a' before writing it
int value_from_itself() {
  int a[4];
  std::fill(std::begin(a), std::end(a), a[0]);
  return a[3];
}
// Intervallet går mellan två arrayer.
// rules: STN-17, STN-75
// expect: not-stone: local variable 'a' is not initialized
int mixed_ends() {
  int a[4];
  int b[4]{};
  std::fill(std::begin(a), std::end(b), 1);
  return a[0];
}
// rules: STN-17, STN-75
// expect: not-stone: local variable 'a' is not initialized: the function reads 'a' before writing it
int filled_on_one_path(int v) {
  int a[4];
  if (v > 0) std::fill(std::begin(a), std::end(a), 1);
  return a[0];
}
// sort läser elementen: ingen `fills`.
// rules: STN-17, STN-75
// expect: not-stone: local variable 'a' is not initialized: the function reads 'a' before writing it
int sort_is_not_fill() {
  int a[4];
  std::sort(std::begin(a), std::end(a));
  return a[0];
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"fill_whole", [] { return fill_whole(3) == 3 ? 0 : 1; }},
    {"ranges_fill_whole", [] { return ranges_fill_whole(3) == 6 ? 0 : 1; }},
    {"out_array", [] { return out_array(3) == 3 ? 0 : 1; }})
#endif
