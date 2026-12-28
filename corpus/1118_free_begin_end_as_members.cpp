// STN-89, STN-191: std::begin, std::cbegin, std::end, std::cend and
// std::data of a std class answer as its members do, also for an
// emptiness test and for the last element `end - 1`; an initializer_list
// given by value to them is the same list. A test against an end says
// something only of a pointer into the object that end belongs to.

#include <array>
#include <initializer_list>
#include <iterator>
#include <ranges>
#include <string_view>

// rules: STN-191
// expect: stone: assuming
int array_first(const std::array<int, 4>& a) { return *std::begin(a); }

// rules: STN-191
// expect: stone: assuming
int array_last(const std::array<int, 4>& a) { return *(std::cend(a) - 1); }

// rules: STN-191
// expect: not-stone: loans: dereferences a pointer, which may be null or one past the end
int array_end(const std::array<int, 4>& a) { return *std::end(a); }

// rules: STN-89
// expect: stone: assuming
char view_last(std::string_view s) {
  if (s.empty()) return 0;
  return *(std::end(s) - 1);
}

// rules: STN-89
// expect: not-stone: loans: steps a pointer, which may be null or one past the end
char view_last_untested(std::string_view s) { return *(std::end(s) - 1); }

// rules: STN-89
// expect: stone: assuming
int list_first(std::initializer_list<int> l) {
  if (l.size() == 0) return 0;
  return *std::begin(l);
}

// rules: STN-89
// expect: stone: assuming
int list_data(std::initializer_list<int> l) {
  if (l.size() == 0) return 0;
  return *std::data(l);
}

// rules: STN-89
// expect: stone: assuming
int list_last(std::initializer_list<int> l) {
  if (l.size() == 0) return 0;
  return *(std::end(l) - 1);
}

// rules: STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
int list_data_untested(std::initializer_list<int> l) { return *std::data(l); }

// rules: STN-89
// expect: stone: assuming
char free_end_test(std::string_view s) {
  auto it = std::begin(s);
  return it == std::end(s) ? 0 : *it;
}

// rules: STN-89
// expect: stone: assuming
char ranges_end_test(std::string_view s) {
  auto it = std::ranges::begin(s);
  return it != std::ranges::cend(s) ? *it : 0;
}

// The end of another object says nothing of it.
// rules: STN-89
// expect: not-stone: loans: dereferences 'it', which may be null or one past the end
char end_of_other_view(std::string_view s, std::string_view t) {
  auto it = s.begin();
  return it == t.end() ? 0 : *it;
}

// rules: STN-191
// expect: not-stone: loans: dereferences 'it', which may be null or one past the end
int end_of_other_array(const std::array<int, 4>& a, const std::array<int, 4>& b) {
  auto it = a.end();
  return it == b.end() ? 0 : *it;
}
