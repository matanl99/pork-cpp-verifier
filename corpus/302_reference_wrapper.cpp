// std::reference_wrapper i lånemodellen (granskning 2026-12-04, C1): get(),
// konverteringen och operator() ger hela det omslutna objektet; ref, cref och
// konstruktorn håller argumentet självt.
#include <functional>
#include <vector>

struct Acc {
  std::vector<int> v;
  // rules: STN-62
  // expect: stone: assuming
  void add(int x) { v.push_back(x); }
};

// rules: STN-62
// expect: not-stone: loans: changes 'a' while 'first' borrows 'a.v[*]' and is used later
int write_through_get(Acc& a) {
  std::reference_wrapper<Acc> r = std::ref(a);
  const int& first = a.v[0];
  r.get().add(1);
  return first;
}

// rules: STN-62
// expect: not-stone: loans: changes 'a[*]' while 'first' borrows 'a.v[*]' and is used later
int write_through_constructed(Acc& a) {
  std::reference_wrapper<Acc> r(a);
  const int& first = a.v[0];
  r.get().add(1);
  return first;
}

// rules: STN-62
// expect: stone: assuming
int read_through_get(Acc& a) {
  std::reference_wrapper<Acc> r = std::ref(a);
  const int& first = a.v[0];
  return first + static_cast<int>(r.get().v.size());
}

// Omslaget som parameter: anroparen får inte skicka det tillsammans med a.
// rules: STN-62
// expect: stone: assuming
int wrapper_parameter(std::reference_wrapper<Acc> r, Acc& a) {
  const int& first = a.v[0];
  r.get().add(1);
  return first;
}

// rules: STN-62
// expect: not-stone: loans: operands 'a[*]' and 'a' of the call to 'wrapper_parameter' may be the same object
int wrapper_with_its_target(Acc& a) {
  std::reference_wrapper<Acc> r(a);
  return wrapper_parameter(r, a);
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"Acc::add", [] { Acc a; a.add(1); return a.v.size() == 1 ? 0 : 1; }},
    {"read_through_get", [] { Acc a{{4}}; return read_through_get(a) == 5 ? 0 : 1; }},
    {"wrapper_parameter", [] { Acc a{{4}}, b{{1}}; return wrapper_parameter(std::ref(b), a) == 4 ? 0 : 1; }})
#endif
