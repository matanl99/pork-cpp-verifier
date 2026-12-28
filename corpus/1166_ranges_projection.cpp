// STN-261: `&P::k`, a pointer to a data member of arithmetic or
// enumeration type, is allowed as the projection argument of a
// std::ranges algorithm, and nowhere else.
#include <algorithm>
#include <functional>
#include <vector>

struct P {
  int k;
  int w;
};

struct Q {
  const int* p;
  int k;
};

// rules: STN-261
// expect: stone: assuming std::ranges::sort, std::vector
int sorted_by_key(std::vector<P> v) {
  std::ranges::sort(v, {}, &P::k);
  return v.empty() ? 0 : v[0].k;
}

// rules: STN-261
// expect: stone: assuming std::ranges::sort, std::vector
int sorted_by_key_descending(std::vector<P> v) {
  std::ranges::sort(v, std::ranges::greater{}, &P::w);
  return v.empty() ? 0 : v[0].w;
}

// rules: STN-261
// expect: stone: assuming std::ranges::find, std::vector
int found_by_key(const std::vector<P>& v) {
  auto it = std::ranges::find(v, 3, &P::k);
  return it == v.end() ? 0 : 1;
}

// rules: STN-261
// expect: not-stone: local variable 'm' has type int P::*
int stored() {
  auto m = &P::k;
  P p{1, 2};
  return p.*m;
}

// rules: STN-261
// expect: not-stone: expression of type const int *Q::* (UnaryOperator)
int pointer_field(std::vector<Q> v) {
  std::ranges::sort(v, {}, &Q::p);
  return 0;
}
