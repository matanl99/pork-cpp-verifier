// BRZ-3: begin() and end() of a local or by-value std::list or
// std::forward_list, given to a std algorithm, write at most the list's
// elements, as for a std::vector: the flow is computed.
// std-trust: builtin

#include <algorithm>
#include <forward_list>
#include <list>
#include <numeric>
#include <pork/annotations.hpp>

namespace list_flow {

// rules: BRZ-3
// expect: bronze: assuming
int remainder_of_sum(std::list<unsigned> marks, unsigned start) {
  PORK_DEPENDS_RESULT(marks, start);
  return static_cast<int>(std::accumulate(marks.begin(), marks.end(), start) % 10);
}

// rules: BRZ-3
// expect: stone: not bronze: the result depends on start, which PORK_DEPENDS does not allow
// expect-violation
int remainder_without_start(std::list<unsigned> marks, unsigned start) {
  PORK_DEPENDS_RESULT(marks);
  return static_cast<int>(std::accumulate(marks.begin(), marks.end(), start) % 10);
}

// rules: BRZ-3
// expect: stone: not bronze: the result depends on marks, which PORK_DEPENDS does not allow
// expect-violation
int remainder_without_marks(std::list<unsigned> marks, unsigned start) {
  PORK_DEPENDS_RESULT(start);
  return static_cast<int>(std::accumulate(marks.begin(), marks.end(), start) % 10);
}

// rules: BRZ-3
// expect: bronze: assuming
int empty_marks(unsigned start) {
  PORK_DEPENDS_RESULT(start);
  std::list<unsigned> marks;
  return static_cast<int>(std::accumulate(marks.begin(), marks.end(), start) % 10);
}

// rules: BRZ-3
// expect: bronze: assuming
int forward_sum(std::forward_list<int> marks, int start) {
  PORK_DEPENDS_RESULT(marks, start);
  return std::accumulate(marks.begin(), marks.end(), start);
}

// fill writes the elements with start: front depends on start and on
// whether the list is empty.
// rules: BRZ-3
// expect: bronze: assuming
int filled_front(std::list<int> marks, int start) {
  PORK_DEPENDS_RESULT(marks, start);
  std::fill(marks.begin(), marks.end(), start);
  return marks.empty() ? 0 : marks.front();
}

// rules: BRZ-3
// expect: stone: not bronze: the result depends on start, which PORK_DEPENDS does not allow
// expect-violation
int filled_front_wrong(std::list<int> marks, int start) {
  PORK_DEPENDS_RESULT(marks);
  std::fill(marks.begin(), marks.end(), start);
  return marks.empty() ? 0 : marks.front();
}

}  // namespace list_flow
