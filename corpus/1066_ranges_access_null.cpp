// STN-89: a function object in std::ranges is the function it names, so
// its result is null as that spelling's is: std::ranges::data(v) is
// std::data(v), null for an empty vector; std::ranges::end(a) is one past
// the end like std::end(a) and a.end(); std::ranges::begin of a
// std::array<T, 0> is its end. With elements, begin and data are not null.

#include <array>
#include <ranges>
#include <string>
#include <vector>

// rules: STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
int data_of_vector(const std::vector<int>& v) { return *std::ranges::data(v); }
// rules: STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
int cdata_of_vector(const std::vector<int>& v) { return *std::ranges::cdata(v); }
// rules: STN-89, STN-191
// expect: not-stone: loans: dereferences a pointer, which may be null
int end_of_array(const int (&a)[4]) { return *std::ranges::end(a); }
// rules: STN-89, STN-191
// expect: not-stone: loans: dereferences a pointer, which may be null or one past the end
int end_of_std_array(const std::array<int, 4>& a) { return *std::ranges::end(a); }
// rules: STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null or one past the end
int begin_of_empty_std_array(const std::array<int, 0>& a) { return *std::ranges::begin(a); }
// rules: STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
int data_of_empty_std_array(const std::array<int, 0>& a) { return *std::ranges::data(a); }
// A class of the program's own: std::ranges::begin(r) is r.begin(), which
// may give null.
struct Range {
  const int* first;
  const int* last;
  // rules: STN-89
  // expect: stone
  const int* begin() const { return first; }
  // rules: STN-89
  // expect: stone
  const int* end() const { return last; }
};
// rules: STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
int begin_of_own_range(const Range& r) { return *std::ranges::begin(r); }

// rules: STN-89
// expect: stone: assuming
int begin_of_array(const int (&a)[4]) { return *std::ranges::begin(a); }
// rules: STN-89
// expect: stone: assuming
int begin_of_std_array(const std::array<int, 4>& a) { return *std::ranges::begin(a); }
// rules: STN-89
// expect: stone: assuming
int data_of_std_array(const std::array<int, 4>& a) { return *std::ranges::data(a); }
// rules: STN-89
// expect: stone: assuming
int data_of_array(const int (&a)[4]) { return *std::ranges::cdata(a); }
// rules: STN-89
// expect: stone: assuming
char data_of_string(const std::string& s) { return *std::ranges::data(s); }
