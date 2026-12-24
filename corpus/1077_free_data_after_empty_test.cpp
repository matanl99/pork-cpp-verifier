// STN-112: std::data(c), std::ranges::data(c) and std::ranges::cdata(c)
// are c.data(): null only when c is empty, so a test of c's emptiness
// makes them non-null on its branch, as it makes c.data(). Untested, all
// of them may be null. The std::data overload for a container is trusted
// by the case's own trust file.

// std-trust: builtin

#include <ranges>
#include <vector>

// rules: STN-112
// expect: stone: assuming
int first_by_member(const std::vector<int>& v) {
  if (v.empty()) return 0;
  return *v.data();
}
// rules: STN-112
// expect: stone: assuming
int first_by_free_data(const std::vector<int>& v) {
  if (v.empty()) return 0;
  return *std::data(v);
}
// rules: STN-112
// expect: stone: assuming
int first_by_ranges_data(const std::vector<int>& v) {
  if (v.empty()) return 0;
  return *std::ranges::data(v);
}
// rules: STN-112
// expect: stone: assuming
int first_by_ranges_cdata(const std::vector<int>& v) {
  if (v.empty()) return 0;
  const int* p = std::ranges::cdata(v);
  return *p;
}

// rules: STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int untested_free_data(const std::vector<int>& v) { return *std::data(v); }
// rules: STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int untested_ranges_data(const std::vector<int>& v) { return *std::ranges::data(v); }
// rules: STN-112
// expect: not-stone: loans: dereferences 'p', which may be null
int tested_other(const std::vector<int>& v, const std::vector<int>& w) {
  if (w.empty()) return 0;
  const int* p = std::data(v);
  return *p;
}
