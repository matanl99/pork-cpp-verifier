// pork-args: --silver --vector-bound 8 --vector-growth=0
//
// std::allocator<T> has one value (SLV-35): get_allocator() of a string
// gives it, and two allocators compare equal ([allocator.globals]).
// std-trust: builtin

#include <cassert>
#include <memory>
#include <string>

// rules: SLV-35
// expect: silver: assuming
int same_allocator() {
  std::string s("ABCA");
  auto a = s.get_allocator();
  assert(a == std::allocator<char>{});
  assert(!(a != std::allocator<char>{}));
  return 1;
}

// rules: SLV-35
// expect: stone: not silver (error): assertion
int different_allocator_wrong() {
  std::string s("ABCA");
  auto a = s.get_allocator();
  assert(a != std::allocator<char>{});
  return 1;
}
