// std: c++20
// Före C++23 förlängs bara temporären som __range binds till: strängen i
// std::string_view(make_string()) dör vid slutet av uttrycket (STN-151).
#include <string>
#include <string_view>

// rules: STN-151
// expect: stone: assuming
std::string make_string() { return "abc"; }

// rules: STN-151
// expect: not-stone: loans: the range-for iterator borrows a temporary that is destroyed at the end of the full-expression: 'make_string()'
int view_of_temporary() {
  int n = 0;
  for (char c : std::string_view(make_string())) n += c;
  return n;
}
