// STN-177: Silver proves that a comparator is a strict weak
// order (irreflexive, asymmetric, transitive, incomparability transitive)
// for every value of its parameter type. A caller whose comparator is not
// proved has that as its reason.
// pork-args: --silver
// std-trust: builtin
#include <algorithm>
#include <vector>

struct Point {
  int x = 0;
  int y = 0;
};

// rules: SLV-1
// expect: silver
bool by_row(Point a, Point b) { return a.x < b.x || (a.x == b.x && a.y < b.y); }

// Values whose halves are within two of each other count as equal:
// incomparability is not transitive (0 ~ 4, 4 ~ 8, but 0 < 8).
// rules: SLV-1
// expect: silver
bool clearly_less(int a, int b) { return a / 2 < b / 2 - 2; }

// rules: STN-177
// expect: stone: not silver: cannot translate to C: std::sort
void sort_rows(std::vector<Point>& points) {
  std::sort(points.begin(), points.end(), by_row);
}

// rules: STN-177
// expect: stone: not silver: the comparator 'clearly_less' is not shown to be a strict weak order: strict weak order of 'clearly_less' ([alg.sorting]): incomparability is transitive
void sort_roughly(std::vector<int>& xs) {
  std::sort(xs.begin(), xs.end(), clearly_less);
}
