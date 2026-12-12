// STN-177: a comparator from the program (a function, a
// lambda, a class with operator()) given to a std function that orders by it
// must be a strict weak order ([alg.sorting]/3). Stone assumes it and says so
// ("strict weak order 'name'"); Silver proves it on the comparator.
// std-trust: builtin
#include <algorithm>
#include <queue>
#include <set>
#include <vector>

struct Point {
  int x = 0;
  int y = 0;
};

// rules: STN-177
// expect: stone
inline bool shorter(int a, int b) { return a < b; }

// rules: STN-177
// expect: stone
inline bool row_major(Point a, Point b) { return a.x < b.x || (a.x == b.x && a.y < b.y); }

struct Descending {
  // rules: STN-177
  // expect: stone
  bool operator()(int a, int b) const { return a > b; }
};

// rules: STN-177
// expect: stone: assuming std::sort, std::vector::begin, std::vector::end, strict weak order 'shorter'
void sort_lengths(std::vector<int>& lengths) {
  std::sort(lengths.begin(), lengths.end(), shorter);
}

// rules: STN-177
// expect: stone: assuming std::ranges::sort, strict weak order 'row_major', type
void sort_points(std::vector<Point>& points) {
  std::ranges::sort(points, row_major);
}

// rules: STN-177
// expect: stone: assuming std::ranges::sort, strict weak order 'lambda at line 45'
void sort_down(std::vector<int>& xs) {
  std::ranges::sort(xs, [](int a, int b) { return a > b; });
}

// rules: STN-177
// expect: stone: assuming std::min_element, std::vector::begin, std::vector::empty, std::vector::end, strict weak order 'Descending::operator()', type
int largest(const std::vector<int>& xs) {
  if (xs.empty()) return 0;
  return *std::min_element(xs.begin(), xs.end(), Descending{});
}

// rules: STN-177
// expect: stone: assuming
std::size_t distinct_count(const std::vector<int>& xs) {
  const std::set<int, Descending> seen(xs.begin(), xs.end());
  return seen.size();
}

// A standard function object is no assumption.
// rules: STN-177
// expect: stone: assuming std::sort, std::vector::begin, std::vector::end, type
void sort_greater(std::vector<int>& xs) {
  std::sort(xs.begin(), xs.end(), std::greater<>{});
}

// Counter case (part A): a range form called as a statement with a function
// that is only `a <= b`.
// rules: STN-177
// expect: stone
inline bool not_longer(int a, int b) { return a <= b; }

// rules: STN-177
// expect: not-stone: calls std::ranges::sort with the comparator 'not_longer' (a <= b), which is not a strict weak ordering
void sort_with_ties(std::vector<int>& xs) {
  std::ranges::sort(xs, not_longer);
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"sort_lengths", [] {
                  std::vector<int> v{3, 1, 2};
                  sort_lengths(v);
                  return v[0] == 1 && v[2] == 3 ? 0 : 1;
                }},
               {"largest", [] { return largest({4, 9, 1}) == 9 ? 0 : 1; }},
               {"distinct_count", [] { return distinct_count({1, 1, 2}) == 2 ? 0 : 1; }});
#endif
