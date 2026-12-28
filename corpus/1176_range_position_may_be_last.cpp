// std-trust: builtin
//
// STN-77, STN-191: a std algorithm that returns a position in a range of
// pointers (resultIn: std::find, std::lower_bound, std::min_element,
// std::remove, std::rotate) may return last: the value is not found, the
// range is empty. The result is an element only when last is one, so it is
// dereferenced only after a test against the end, as for end() itself.
#include <algorithm>
#include <array>
#include <iterator>

// rules: STN-77, STN-191
// expect: not-stone: loans: dereferences a pointer, which may be null or one past the end
int read_find(void) {
  int a[4] = {1, 2, 3, 4};
  return *std::find(a, a + 4, 9);
}

// rules: STN-77, STN-191
// expect: not-stone: loans: dereferences 'r', which may be null or one past the end
int read_find_local(void) {
  int a[4] = {1, 2, 3, 4};
  const int* r = std::find(a, std::end(a), 9);
  return *r;
}

// rules: STN-77, STN-191
// expect: not-stone: loans: dereferences a pointer, which may be null or one past the end
int read_lower_bound(void) {
  int a[2] = {1, 2};
  return *std::lower_bound(a, a + 2, 9);
}

// rules: STN-77, STN-191
// expect: not-stone: loans: dereferences a pointer, which may be null or one past the end
int read_min_element_of_none(void) {
  int a[4] = {1, 2, 3, 4};
  return *std::min_element(std::end(a), std::end(a));
}

// rules: STN-77, STN-191
// expect: not-stone: loans: dereferences a pointer, which may be null or one past the end
int read_find_in_std_array(const std::array<int, 4>& a) {
  return *std::find(a.begin(), a.end(), 9);
}

// rules: STN-77, STN-191
// expect: not-stone: loans: dereferences 'r', which may be null or one past the end
int read_remove_end(std::array<int, 3>& v) {
  auto r = std::remove(v.begin(), v.end(), 2);
  return *r;
}

// rules: STN-77, STN-191
// expect: not-stone: loans: dereferences a pointer, which may be null or one past the end
int read_ranges_find_in_std_array(const std::array<int, 4>& a) {
  return *std::ranges::find(a, 9);
}

// rules: STN-77, STN-191
// expect: not-stone: loans: dereferences 'r', which may be null or one past the end
int read_ranges_min_element_local(const std::array<int, 0>& a) {
  const auto r = std::ranges::min_element(a);
  return *r;
}

// Tested against the end first.
// rules: STN-77, STN-191
// expect: stone: assuming
int read_found(void) {
  int a[4] = {1, 2, 3, 4};
  const int* r = std::find(a, std::end(a), 3);
  return r != std::end(a) ? *r : 0;
}

// rules: STN-77, STN-191
// expect: stone: assuming
int read_found_in_std_array(const std::array<int, 4>& a) {
  const auto r = std::find(a.begin(), a.end(), 3);
  return r != a.end() ? *r : 0;
}

// The end of another array says nothing of r.
// rules: STN-77, STN-191
// expect: not-stone: loans: dereferences 'r', which may be null or one past the end
int read_tested_against_another_end(void) {
  int a[4] = {1, 2, 3, 4};
  int b[4] = {1, 2, 3, 4};
  const int* r = std::find(a, std::end(a), 3);
  return r != std::end(b) ? *r : 0;
}

// rules: STN-77, STN-191
// expect: stone: assuming
int read_ranges_found_in_std_array(const std::array<int, 4>& a) {
  const auto r = std::ranges::find(a, 3);
  return r != a.end() ? *r : 0;
}

// A range whose last is itself an element: every position of it is one.
// rules: STN-77, STN-191
// expect: stone: assuming
int read_find_in_prefix(void) {
  int a[4] = {1, 2, 3, 4};
  return *std::find(a, a + 3, 9);
}
