// STN-89: std::ranges::begin, cbegin and end of a std::string_view or an
// initializer_list answer as the members do: begin() is null for an empty
// view unless the view is known not to be empty, and end() is one past
// the last element.

#include <initializer_list>
#include <ranges>
#include <string_view>
#include <vector>

// rules: STN-89
// expect: not-stone: loans: dereferences 'it', which may be null or one past the end
char begin_of_view(std::string_view s) {
  auto it = std::ranges::begin(s);
  return *it;
}

// rules: STN-89
// expect: not-stone: loans: dereferences 'it', which may be null or one past the end
char cbegin_of_view(std::string_view s) {
  auto it = std::ranges::cbegin(s);
  return *it;
}

// rules: STN-89
// expect: not-stone: loans: dereferences 'it', which may be null or one past the end
char end_of_view(std::string_view s) {
  auto it = std::ranges::end(s);
  return *it;
}

// rules: STN-89
// expect: not-stone: loans: steps 'it', which may be null or one past the end
char last_of_view(std::string_view s) {
  auto it = std::ranges::end(s);
  return *(it - 1);
}

// rules: STN-89
// expect: not-stone: loans: dereferences 'it', which may be null or one past the end
int begin_of_list(std::initializer_list<int> l) {
  auto it = std::ranges::begin(l);
  return *it;
}

// rules: STN-89
// expect: stone: assuming
int begin_of_list_with_elements() {
  const std::initializer_list<int> l = {1, 2};
  auto it = std::ranges::begin(l);
  return *it;
}

// rules: STN-89
// expect: stone: assuming
char member_begin_after_test(std::string_view s) {
  if (s.empty()) return 0;
  auto it = s.begin();
  return *it;
}

// A vector's iterator is a class: whether it is valid is Silver's.
// rules: STN-89
// expect: stone: assuming
int begin_of_vector(const std::vector<int>& v) {
  auto it = std::ranges::begin(v);
  return *it;
}
