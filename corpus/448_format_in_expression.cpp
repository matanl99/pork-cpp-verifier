// STN-170: std::format takes its arguments as Args&&, but formats a scalar or
// a string by reading it. A call may therefore be part of a larger expression
// (STN-20): only a real write next to it is a side effect.
// std-trust: builtin

#include <format>
#include <iostream>
#include <string>

// rules: STN-170, STN-20
// expect: stone: assuming output std::cout
void show(int x, int y) { std::cout << std::format("x = {}\ty = {}", x, y) << std::endl; }

// rules: STN-170, STN-20
// expect: stone: assuming output std::cout
void show_locals() {
  int x = 1;
  std::string s = "a";
  std::cout << std::format("{} {}", x, s) << '\n';
}

// rules: STN-170, STN-20
// expect: stone: assuming std::basic_string::size, std::format
int width(int x) { return static_cast<int>(std::format("{}", x).size()) + x; }

// The expression also writes x.
// rules: STN-20
// expect: not-stone: side effect inside expression: ++
void show_and_count(int x) { std::cout << std::format("{} {}", x, x++) << '\n'; }
