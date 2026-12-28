// pork-args: --silver
// std-trust: builtin
//
// std::size(c), std::ssize(c) and std::empty(c) are c.size(), the signed
// size and c.empty() ([iterator.range]); std::ranges::size and
// std::ranges::empty likewise ([range.prim.size], [range.prim.empty]). Of
// an array they are its length N. Silver answers them as the members: a
// test with them guards a read as `!c.empty()` does, and a read the test
// does not cover is found.

#include <iterator>
#include <ranges>
#include <string_view>
#include <vector>

// rules: SLV-24
// expect: silver: assuming
int first_after_empty(const std::vector<int>& v) {
  if (std::empty(v)) return 0;
  return v.front();
}

// rules: SLV-24
// expect: silver: assuming
int last_after_size(const std::vector<int>& v) {
  if (std::size(v) == 0) return 0;
  return v[std::size(v) - 1];
}

// rules: SLV-24
// expect: silver: assuming
long size_minus_one(const std::vector<int>& v) { return std::ssize(v) - 1; }

// rules: SLV-24
// expect: silver: assuming
char first_of_view(std::string_view s) { return std::ranges::empty(s) ? '\0' : s[0]; }

// rules: SLV-24
// expect: silver: assuming
int last_of_array(const int (&a)[4]) { return a[std::size(a) - 1]; }

// rules: SLV-24
// expect: stone: not silver (error): precondition of 'std::vector::front': !empty()
int first_after_pop(std::vector<int>& v) {
  if (std::empty(v)) return 0;
  v.pop_back();
  return v.front();
}

// rules: SLV-24
// expect: stone: not silver (error): precondition of 'std::vector::operator[]': index < size()
int second_after_empty(const std::vector<int>& v) {
  if (std::empty(v)) return 0;
  return v[1];
}
