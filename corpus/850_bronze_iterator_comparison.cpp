// std-trust: builtin
//
// Comparing two iterators of std reads them and writes through neither:
// the flow is computed, and the result depends on the container.

#include <algorithm>
#include <map>
#include <unordered_map>
#include <vector>
#include <pork/annotations.hpp>

// rules: BRZ-3
// expect: bronze: assuming
bool vector_not_empty() {
  PORK_DEPENDS_RESULT();
  std::vector<int> v{1, 2, 3};
  return v.begin() != v.end();
}

// rules: BRZ-3
// expect: bronze: assuming
bool map_and_unordered_map_find() {
  PORK_DEPENDS_RESULT();
  std::map<int, int> m{{1, 10}, {2, 20}};
  std::unordered_map<int, int> u{{3, 30}};
  return m.find(2) != m.end() && u.find(3) != u.end();
}

// rules: BRZ-3
// expect: bronze: assuming
bool depends_on_the_elements(int x) {
  PORK_DEPENDS_RESULT(x);
  std::vector<int> v{x, 2};
  return std::find(v.begin(), v.end(), 3) != v.end();
}

// rules: BRZ-3
// expect: stone: not bronze: the result depends on v, which PORK_DEPENDS does not allow
// expect-violation
bool a_parameter_is_read(const std::vector<int>& v) {
  PORK_DEPENDS_RESULT();
  return v.begin() == v.end();
}
