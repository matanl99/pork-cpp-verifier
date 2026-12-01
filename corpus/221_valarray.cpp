// std::valarray ([template.valarray]) är varken gsl::Owner eller
// gsl::Pointer men äger sina element genom egna pekarfält och har en egen
// destruktor: ett element eller en vy (slice_array) lånar dess ägda
// lagring (STN-132).
// pork-args: --no-warnings
#include <valarray>

// rules: STN-132, STN-62
// expect: not-stone: loans: changes 'v' while 'e' borrows 'v[*]' and is used later
int element_resize() {
  std::valarray<int> v(3);
  const int& e = v[0];
  v.resize(1000);
  return e;
}

// rules: STN-132, STN-62
// expect: not-stone: loans: changes 'v' while 's' borrows 'v[*]' and is used later
int slice_after_assign() {
  std::valarray<int> v(3);
  std::slice_array<int> s = v[std::slice(0, 2, 1)];
  v = std::valarray<int>(1000);
  s = 5;
  return 1;
}

// rules: STN-132
// expect: stone: assuming
int copy_then_resize() {
  std::valarray<int> v(3);
  const int e = v[0];
  v.resize(1000);
  return e;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"element_resize", [] { return element_resize() == 12345 ? 1 : 0; }},
    {"slice_after_assign", [] { return slice_after_assign() == 12345 ? 1 : 0; }},
    {"copy_then_resize", [] { return copy_then_resize(); }})
#endif
