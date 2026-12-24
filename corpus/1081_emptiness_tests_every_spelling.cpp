// STN-89, STN-112: begin() of a std::initializer_list and data() of a
// std::vector are null only when the object is empty. Every test of
// emptiness makes them non-null on its branch: size() against 0,
// std::empty and std::size, begin() against end(), a local list written
// with elements, and a push_back or emplace_back just before. The wrong
// branch, the wrong object or a change after the test leaves them maybe
// null. The free std functions are trusted by the case's own trust file.

// std-trust: builtin

#include <initializer_list>
#include <iterator>
#include <ranges>
#include <vector>

// rules: STN-89
// expect: stone: assuming
int first_unless_empty(std::initializer_list<int> l) {
  if (l.size() == 0) return 0;
  return *l.begin();
}
// rules: STN-89
// expect: stone: assuming
int first_if_any(std::initializer_list<int> l) {
  if (l.size() > 0) return *l.begin();
  return 0;
}
// rules: STN-89
// expect: stone: assuming
int first_if_begin_is_not_end(std::initializer_list<int> l) {
  if (l.begin() != l.end()) return *l.begin();
  return 0;
}
// rules: STN-89
// expect: stone: assuming
int first_unless_std_empty(std::initializer_list<int> l) {
  if (std::empty(l)) return 0;
  return *l.begin();
}
// rules: STN-89
// expect: stone: assuming
int first_of_written_list() {
  const std::initializer_list<int> l = {4, 5, 6};
  return *l.begin();
}
// rules: STN-112
// expect: stone: assuming
int first_after_push(std::vector<int>& v) {
  v.push_back(7);
  return *v.data();
}
// rules: STN-112
// expect: stone: assuming
int first_after_emplace(std::vector<int>& v) {
  v.emplace_back(8);
  return *v.data();
}
// rules: STN-112
// expect: stone: assuming
int first_unless_ranges_empty(const std::vector<int>& v) {
  if (std::ranges::empty(v)) return 0;
  return *v.data();
}
// rules: STN-112
// expect: stone: assuming
int first_if_std_size(const std::vector<int>& v) {
  if (std::size(v) != 0) return *v.data();
  return 0;
}

// rules: STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
int first_when_empty(std::initializer_list<int> l) {
  if (l.begin() == l.end()) return *l.begin();
  return 0;
}
// rules: STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
int first_of_the_other(std::initializer_list<int> l, std::initializer_list<int> m) {
  if (m.size() == 0) return 0;
  return *l.begin();
}
// rules: STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
int begin_against_another_end(std::initializer_list<int> l, std::initializer_list<int> m) {
  if (l.begin() != m.end()) return *l.begin();
  return 0;
}
// rules: STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int first_after_push_and_pop(std::vector<int>& v) {
  v.push_back(9);
  v.pop_back();
  return *v.data();
}
