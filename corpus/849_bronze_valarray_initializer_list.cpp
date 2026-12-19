// std-trust: builtin
//
// A local std::valarray owns its elements and a local
// std::initializer_list only reads its own: a member call on either is a
// place the flow follows.

#include <initializer_list>
#include <valarray>
#include <pork/annotations.hpp>

// rules: BRZ-3
// expect: bronze: assuming
int valarray_size() {
  PORK_DEPENDS_RESULT();
  std::valarray<int> v{1, 2, 3};
  return static_cast<int>(v.size());
}

// rules: BRZ-3
// expect: bronze: assuming
int initializer_list_size() {
  PORK_DEPENDS_RESULT();
  const std::initializer_list<int> l{1, 2, 3};
  return static_cast<int>(l.size());
}

// rules: BRZ-3
// expect: bronze: assuming
int valarray_sum(int x) {
  PORK_DEPENDS_RESULT(x);
  std::valarray<int> v{x, 1};
  return v.sum();
}

// rules: BRZ-3
// expect: stone: not bronze: the result depends on y, which PORK_DEPENDS does not allow
// expect-violation
int valarray_write(int x, int y) {
  PORK_DEPENDS_RESULT(x);
  std::valarray<int> v{x, 2};
  int& r = v[0];
  r = y;
  return v[0];
}
