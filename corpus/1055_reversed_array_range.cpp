// STN-191: a range [first, last) of one array, given to a std function,
// member or constructor, whose end lies before its start is undefined
// whatever the elements are ([iterator.requirements.general]: last shall be
// reachable from first). Rejected in Stone, also in the forms that need no
// permission (std::begin, std::end). An empty range is a range.

#include <algorithm>
#include <iterator>
#include <memory>
#include <numeric>
#include <vector>

// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 4 to element 0: the end lies before the start
bool reversed(const int (&a)[4]) { return std::find(std::end(a), std::begin(a), 1) != std::begin(a); }
// rules: STN-191
// expect: not-stone: calls std::accumulate with a range of 'a' from element 3 to element 0
int reversed_local() {
  int a[3] = {1, 2, 3};
  return std::accumulate(std::cend(a), std::cbegin(a), 0);
}
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 3 to element 1
bool reversed_steps(const int (&a)[4]) { return std::find(std::begin(a) + 3, std::begin(a) + 1, 1) != std::end(a); }

struct Grid {
  int cells[2][3];
  int row[4];
};
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'g.cells[1]' from element 3 to element 0
bool reversed_row(const Grid& g) { return std::find(std::end(g.cells[1]), std::begin(g.cells[1]), 1) != std::end(g.cells[1]); }
// rules: STN-191
// expect: not-stone: calls std::equal with a range of 'b' from element 4 to element 0
bool reversed_second(const int (&a)[4], const int (&b)[4]) {
  return std::equal(std::begin(a), std::end(a), std::end(b), std::begin(b));
}
// rules: STN-191
// expect: not-stone: calls std::vector::insert with a range of 'a' from element 4 to element 0
void reversed_insert(std::vector<int>& v, const int (&a)[4]) { v.insert(v.end(), std::end(a), std::begin(a)); }
// rules: STN-191
// expect: not-stone: calls std::vector::vector with a range of 'a' from element 4 to element 0
std::vector<int> reversed_construct(const int (&a)[4]) { return std::vector<int>(std::end(a), std::begin(a)); }

// The same range spelled with &a[k] and with std::next or std::prev and a
// constant count.
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 3 to element 0
bool reversed_addresses(const int (&a)[4]) { return std::find(&a[3], &a[0], 1) != &a[0]; }
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'g.cells[1]' from element 2 to element 0
bool reversed_row_addresses(const Grid& g) { return std::find(&g.cells[1][2], &g.cells[1][0], 1) != &g.cells[1][0]; }
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 3 to element 0
bool reversed_next(const int (&a)[4]) { return std::find(std::next(std::begin(a), 3), std::begin(a), 1) != std::end(a); }
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 2 to element 1
bool reversed_prev(const int (&a)[4]) {
  return std::find(std::prev(std::end(a), 2), std::prev(std::end(a), 3), 1) != std::end(a);
}
// std::ranges::next/prev, function objects: the same steps as std::next/prev.
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 3 to element 0
bool reversed_ranges_next(const int (&a)[4]) {
  return std::find(std::ranges::next(std::begin(a), 3), std::begin(a), 1) != std::end(a);
}
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 1 to element 0
bool reversed_ranges_next_one(const int (&a)[4]) {
  return std::find(std::ranges::next(std::begin(a)), std::begin(a), 1) != std::end(a);
}
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 3 to element 1
bool reversed_ranges_prev(const int (&a)[4]) {
  return std::find(std::ranges::prev(std::end(a), 1), std::ranges::prev(std::end(a), 3), 1) != std::end(a);
}
// The address of a[k] in every spelling: std::addressof, the builtin, and
// &*(a + k).
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 3 to element 0
bool reversed_addressof(const int (&a)[4]) {
  return std::find(std::addressof(a[3]), std::addressof(a[0]), 1) != std::end(a);
}
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 3 to element 1
bool reversed_builtin_addressof(const int (&a)[4]) {
  return std::find(__builtin_addressof(a[3]), __builtin_addressof((a[1])), 1) != std::end(a);
}
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 3 to element 0
bool reversed_address_of_element(const int (&a)[4]) { return std::find(&*(a + 3), &*(a + 0), 1) != std::end(a); }

// rules: STN-191
// expect: stone: assuming
bool whole(const int (&a)[4]) { return std::find(std::begin(a), std::end(a), 1) != std::end(a); }
// rules: STN-191
// expect: stone: assuming
bool empty_at_start(const int (&a)[4]) { return std::find(std::begin(a), std::begin(a), 1) != std::end(a); }
// rules: STN-191
// expect: stone: assuming
bool empty_at_end(const int (&a)[4]) { return std::find(std::end(a), std::end(a), 1) != std::end(a); }
// rules: STN-191
// expect: stone: assuming
void forward_insert(std::vector<int>& v, const int (&a)[4]) { v.insert(v.end(), std::begin(a), std::end(a)); }
// rules: STN-191
// expect: stone: assuming
bool forward_addresses(const int (&a)[4]) { return std::find(&a[0], &a[3], 1) != &a[3]; }
// rules: STN-191
// expect: stone: assuming
bool forward_addressof(const int (&a)[4]) {
  return std::find(std::addressof(a[0]), std::addressof(a[3]), 1) != std::end(a);
}
// rules: STN-191
// expect: stone: assuming
bool forward_ranges_next(const int (&a)[4]) {
  return std::find(std::begin(a), std::ranges::next(std::begin(a), 3), 1) != std::end(a);
}
// rules: STN-191
// expect: stone: assuming
bool empty_next(const int (&a)[4]) { return std::find(&a[2], std::next(std::begin(a), 2), 1) != std::end(a); }
