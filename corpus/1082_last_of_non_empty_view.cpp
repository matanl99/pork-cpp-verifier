// STN-89: c.end() - 1 on a std::string_view or initializer_list known not
// to be empty is its last element. Only 1 is known: the model knows that c
// is not empty, not its size. Without the test, or further back, it may be
// null or one past the end.

// std-trust: builtin

#include <initializer_list>
#include <string_view>

// rules: STN-89
// expect: stone: assuming
char last_of_view(std::string_view s) {
  if (s.empty()) return 0;
  return *(s.end() - 1);
}
// rules: STN-89
// expect: stone: assuming
int last_or_zero(std::initializer_list<int> l) { return l.size() > 0 ? *(l.end() - 1) : 0; }
// rules: STN-89
// expect: stone: assuming
int last_of_written_list() {
  const std::initializer_list<int> l = {2, 4};
  return *(l.end() - 1);
}

// rules: STN-89
// expect: not-stone: loans: steps a pointer, which may be null or one past the end
char last_untested(std::string_view s) { return *(s.end() - 1); }
// rules: STN-89
// expect: not-stone: loans: steps a pointer, which may be null or one past the end
int last_when_empty(std::initializer_list<int> l) { return l.size() == 0 ? *(l.end() - 1) : 0; }
// rules: STN-89
// expect: not-stone: loans: steps a pointer, which may be null or one past the end
char second_to_last(std::string_view s) {
  if (s.empty()) return 0;
  return *(s.end() - 2);
}
