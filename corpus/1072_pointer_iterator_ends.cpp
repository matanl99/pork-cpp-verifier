// STN-89, STN-112: where a std class's iterator is a pointer, begin() of a
// std::string_view or a std::initializer_list is data(), null when it is
// empty, and end() is one past the end: neither is read through untested.
// A test of emptiness or against end() makes the pointer non-null on its
// branch.
// std-trust: builtin

#include <algorithm>
#include <initializer_list>
#include <string_view>

// rules: STN-89, STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
char first_of_view(std::string_view s) { return *s.begin(); }
// rules: STN-89, STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int first_of_list(std::initializer_list<int> l) { return *l.begin(); }
// rules: STN-89, STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null or one past the end
char at_the_end(std::string_view s) { return *s.end(); }
// rules: STN-89, STN-112
// expect: not-stone: loans: steps a pointer, which may be null or one past the end
int last_of_list(std::initializer_list<int> l) { return *(l.end() - 1); }

// rules: STN-89, STN-112
// expect: stone: assuming
char first_if_any(std::string_view s) {
  if (s.empty()) return 0;
  return *s.begin();
}
// rules: STN-89, STN-112
// expect: stone: assuming
char found_or_zero(std::string_view s) {
  const char* p = std::find(s.begin(), s.end(), 'x');
  return p != s.end() ? *p : 0;
}
// rules: STN-89, STN-112
// expect: stone: assuming
int sum(std::initializer_list<int> l) {
  int total = 0;
  for (int x : l) total += x;
  return total;
}
