// pork-args: --silver
// std-trust: builtin
//
// SLV-181: a reverse iterator over a pointer, of a std::array, a
// std::string_view or an array of the program's own, is its base: rbegin()
// is the end, *r the element before it. std::rbegin(c) is c.rbegin() and,
// of an array, the reverse iterator of a + N; std::ranges::rbegin and the
// other spellings likewise. *r requires r != rend().

#include <array>
#include <cassert>
#include <iterator>
#include <ranges>
#include <string_view>

struct Pair { int x; int y; };

// rules: SLV-181
// expect: silver: assuming
int last_of_std_array(int x) {
  std::array<int, 3> a{1, 2, x};
  auto r = a.rbegin();
  assert(*r == x);
  ++r;
  ++r;
  assert(*r == 1);
  ++r;
  assert(r == a.rend());
  return 0;
}

// rules: SLV-181
// expect: silver: assuming
int sum_of_c_array_backwards(const int (&a)[3]) {
  int last = 0;
  for (auto r = std::rbegin(a); r != std::rend(a); ++r)
    if (*r > 0) last = *r;
  return last;
}

// rules: SLV-181
// expect: silver: assuming
int field_of_last(const std::array<Pair, 2>& a) { return a.rbegin()->y; }

// rules: SLV-181
// expect: silver: assuming
char last_of_view(std::string_view s) {
  auto r = std::ranges::rbegin(s);
  if (r == std::ranges::rend(s)) return 0;
  return *r;
}

// rules: SLV-181
// expect: stone: not silver (error): precondition of 'std::reverse_iterator::operator*': it != rend()
int read_of_empty_array(const std::array<int, 0>& a) { return *a.rbegin(); }

// rules: SLV-181
// expect: stone: not silver (error): precondition of 'std::reverse_iterator::operator*': it != rend()
char read_of_view_that_may_be_empty(std::string_view s) { return *std::rbegin(s); }

// rules: SLV-181
// expect: stone: not silver (error): precondition of 'std::reverse_iterator::operator*': it != rend()
int past_the_first(const std::array<int, 2>& a) {
  auto r = a.rbegin();
  ++r;
  ++r;
  return *r;
}

// rules: SLV-181
// expect: stone: not silver (error): precondition of 'std::reverse_iterator::operator--': it != rbegin()
int before_rbegin(const int (&a)[2]) {
  auto r = std::rbegin(a);
  --r;
  return 0;
}
