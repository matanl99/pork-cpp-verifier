// pork-args: --silver --vector-bound 8 --vector-growth=0
//
// The model has no capacity (SLV-35): capacity() and max_size() are some
// value at least size(), shrink_to_fit() keeps the characters. Nothing
// more is portable, so an exact capacity is not known.
// std-trust: builtin

#include <cassert>
#include <string>
#include <string_view>

// rules: SLV-35
// expect: silver: assuming
int at_least_size() {
  std::string s("ABCA");
  assert(s.capacity() >= s.size() && s.max_size() >= 4);
  s.shrink_to_fit();
  assert(s == "ABCA");
  std::string_view v("ABCA");
  assert(v.max_size() >= 4);
  return 1;
}

// No exact capacity after shrink_to_fit.
// rules: SLV-35
// expect: stone: not silver (error): assertion
int exact_capacity_wrong() {
  std::string s("ABCA");
  s.shrink_to_fit();
  assert(s.capacity() == 4);
  return 1;
}

// rules: SLV-35
// expect: stone: not silver (not supported yet): Silver does not handle std::string::capacity after reserve
int after_reserve() {
  std::string s("ABCA");
  s.reserve(6);
  assert(s.capacity() >= 6);
  return 1;
}
