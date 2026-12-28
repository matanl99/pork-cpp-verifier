// pork-args: --silver
//
// SLV-95, SLV-131, SLV-167: std::stable_sort and std::ranges::stable_sort
// are std::sort's insertion sort, which keeps equivalent elements in
// order ([stable.sort]): over a std::vector, a std::string, a whole span,
// two positions of an array, with std::less or std::greater. Errors after
// the sort are found as after std::sort; a comparator of the program is
// not translated yet.

#include <algorithm>
#include <array>
#include <functional>
#include <span>
#include <vector>

// rules: SLV-95
// expect: silver: assuming
int sorted_ends(std::vector<int>& v) {
  std::stable_sort(v.begin(), v.end());
  return v.empty() ? 0 : v.front() <= v.back();
}

// rules: SLV-167
// expect: silver: assuming
int descending(std::vector<int>& v) {
  std::stable_sort(v.begin(), v.end(), std::greater<>{});
  return v.empty() ? 1 : v.front() >= v.back();
}

// rules: SLV-95
// expect: silver: assuming
int whole_vector(std::vector<int>& v) {
  std::ranges::stable_sort(v);
  return v.empty() ? 0 : v.front() <= v.back();
}

// rules: SLV-95
// expect: silver: assuming
int whole_span(std::span<int> s) {
  std::stable_sort(s.begin(), s.end());
  return s.empty() ? 0 : s.front() <= s.back();
}

// rules: SLV-131
// expect: silver: assuming
int c_array(int x) {
  int a[4] = {x, 1, 2, 1};
  std::stable_sort(a, a + 4);
  return a[0] <= a[1] && a[1] <= a[2] && a[2] <= a[3];
}

// The index is past the end after the sort as before it.
// rules: SLV-131
// expect: stone: not silver (error): precondition of 'std::array::operator[]': index < size()
int past_end(int k) {
  std::array<int, 3> a = {3, 1, 2};
  std::stable_sort(a.begin(), a.end());
  return a[static_cast<unsigned>(k)];
}

// rules: SLV-167
// expect: stone: not silver (not supported): cannot translate to C: std::stable_sort with a comparator other than std::less or std::greater
int by_lambda(std::vector<int>& v) {
  std::stable_sort(v.begin(), v.end(), [](int x, int y) { return x < y; });
  return 0;
}
