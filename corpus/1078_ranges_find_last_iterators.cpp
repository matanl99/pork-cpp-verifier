// STN-189, STN-191: the iterator forms of std::ranges::find_last,
// find_last_if and find_last_if_not ([alg.find.last]) read [first, last)
// and give a subrange of it, as std::ranges::find(first, last, x) gives a
// position in it. The range check sees a std::ranges algorithm's iterator
// form: a reversed range of one array is rejected, for find_last as for
// find. Ends of two vectors are two ranges.

#include <algorithm>
#include <ranges>
#include <vector>

// rules: STN-189
// expect: stone: assuming
int last_of_vector(const std::vector<int>& v) {
  auto r = std::ranges::find_last(v.begin(), v.end(), 3);
  return r.empty() ? 0 : 1;
}
// rules: STN-189
// expect: stone: assuming
int last_matching(const std::vector<int>& v) {
  auto r = std::ranges::find_last_if(v.begin(), v.end(), [](int x) { return x > 2; });
  return r.empty() ? 0 : 1;
}
// rules: STN-189
// expect: stone: assuming
int last_not_matching(const std::vector<int>& v) {
  auto r = std::ranges::find_last_if_not(v.begin(), v.end(), [](int x) { return x > 2; });
  return r.empty() ? 0 : 1;
}
// rules: STN-189
// expect: stone: assuming
int last_of_array_part(const int (&a)[4]) {
  auto r = std::ranges::find_last(&a[1], &a[3], 3);
  return r.empty() ? 0 : 1;
}

// rules: STN-191
// expect: not-stone: calls std::ranges::find_last with a range of 'a' from element 3 to element 1
int last_of_reversed(const int (&a)[4]) {
  auto r = std::ranges::find_last(&a[3], &a[1], 3);
  return r.empty() ? 0 : 1;
}
// rules: STN-191
// expect: not-stone: calls std::ranges::find with a range of 'a' from element 3 to element 1
bool find_in_reversed(const int (&a)[4]) { return std::ranges::find(&a[3], &a[1], 3) == &a[1]; }
// rules: STN-189
// expect: not-stone: loans: the range (first, last) of 'std::ranges::find_last'
int ends_of_two(const std::vector<int>& v, const std::vector<int>& w) {
  auto r = std::ranges::find_last(v.begin(), w.end(), 3);
  return r.empty() ? 0 : 1;
}
// rules: STN-189
// expect: not-stone: loans: changes 'v' while 'r' borrows
void changed_while_held(std::vector<int>& v) {
  auto r = std::ranges::find_last(v.begin(), v.end(), 3);
  v.push_back(1);
  (void)r.empty();
}
