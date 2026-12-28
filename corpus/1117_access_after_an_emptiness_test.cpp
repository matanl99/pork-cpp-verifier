// STN-89, STN-78: std::begin, std::data and the std::ranges access objects
// of a std class whose member of that name is only const (std::string_view,
// std::span) read the object as the member does. A test of its emptiness
// stays across them, and two of them in one expression are no calls with
// side effects. On a class of the program's own nothing changes; std::data
// of a std::vector reads it as v.data() does (STN-191).

#include <iterator>
#include <ranges>
#include <span>
#include <string_view>
#include <vector>

// rules: STN-89
// expect: stone: assuming
char ranges_begin(std::string_view s) {
  if (s.empty()) return 0;
  auto it = std::ranges::begin(s);
  return *it;
}

// rules: STN-89
// expect: stone: assuming
char free_begin(std::string_view s) {
  if (s.empty()) return 0;
  auto it = std::begin(s);
  return *it;
}

// rules: STN-89
// expect: stone: assuming
char free_data(std::string_view s) {
  if (s.empty()) return 0;
  const char* p = std::data(s);
  return *p;
}

// rules: STN-89
// expect: stone: assuming
char ranges_data(std::string_view s) {
  if (s.empty()) return 0;
  const char* p = std::ranges::data(s);
  return *p;
}

// rules: STN-89, STN-78
// expect: stone: assuming
char direct(std::string_view s) {
  if (s.empty()) return 0;
  return *std::ranges::begin(s);
}

// rules: STN-89, STN-78
// expect: stone: assuming
int two_in_one(std::span<const int> s) {
  if (s.empty()) return 0;
  return *std::ranges::cdata(s) + *std::begin(s);
}

// rules: STN-89
// expect: stone: assuming
void write_first(std::span<int> s) {
  if (s.empty()) return;
  int* p = std::data(s);
  *p = 1;
}

// rules: STN-89
// expect: not-stone: loans: dereferences 'p', which may be null
char untested(std::string_view s) {
  const char* p = std::data(s);
  return *p;
}

// rules: STN-89
// expect: not-stone: loans: dereferences 'it', which may be null or one past the end
char untested_begin(std::string_view s) {
  auto it = std::begin(s);
  return *it;
}

// A change after the test ends what it said.
// rules: STN-89
// expect: not-stone: loans: dereferences 'p', which may be null
char shrunk(std::string_view& s) {
  if (s.empty()) return 0;
  s.remove_prefix(1);
  const char* p = std::data(s);
  return *p;
}

// The test of another view says nothing of this one.
// rules: STN-89
// expect: not-stone: loans: dereferences 'p', which may be null
char other_view(std::string_view s, std::string_view t) {
  if (s.empty()) return 0;
  const char* p = std::data(t);
  return *p;
}

// std::vector's data() is not only const, but std::data(v) changes no more
// than v.data(), which is no change next to another call.
// rules: STN-78, STN-191
// expect: stone: assuming
int vector_data(std::vector<int>& v) {
  if (v.empty()) return 0;
  return *std::data(v);
}
