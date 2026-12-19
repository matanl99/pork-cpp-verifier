// std-trust: builtin
//
// A local std::span of a whole local container, bound once, is that
// container in the flow: reads and writes through it are reads and
// writes of the container.

#include <array>
#include <span>
#include <utility>
#include <vector>
#include <pork/annotations.hpp>

// rules: BRZ-14
// expect: bronze: assuming
bool size_front_and_subspan() {
  PORK_DEPENDS_RESULT();
  int data[]{1, 2, 3};
  std::span<int> v(data);
  return v.size() == 3 && v.front() == 1 && v.subspan(1).size() == 2;
}

// rules: BRZ-14
// expect: bronze: assuming
int reads_the_vector(int x) {
  PORK_DEPENDS_RESULT(x);
  std::vector<int> d{x};
  std::span<const int> v(d);
  return v.front();
}

// rules: BRZ-14
// expect: stone: not bronze: the result depends on y, which PORK_DEPENDS does not allow
// expect-violation
int a_write_through_it(int x, int y) {
  PORK_DEPENDS_RESULT(x);
  std::array<int, 2> d{x, 0};
  std::span<int> v(d);
  v[1] = y;
  return d[0] + d[1];
}

// rules: BRZ-14
// expect: stone: not bronze: the result depends on y, which PORK_DEPENDS does not allow
// expect-violation
int a_later_write_of_the_array(int x, int y) {
  PORK_DEPENDS_RESULT(x);
  int d[]{x, 0};
  std::span<const int> v(d);
  d[0] = y;
  return v[0];
}

// rules: BRZ-3, BRZ-14
// expect: stone: not bronze: flow not computed
// expect-violation
int made_to_view_another(int x, int y) {
  PORK_DEPENDS_RESULT(x);
  int a[]{x};
  int b[]{y};
  std::span<int> v(a);
  std::span<int> w(b);
  std::swap(v, w);
  return v[0];
}
