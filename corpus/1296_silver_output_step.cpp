// pork-args: --silver --silver-eva=false --silver-hunt=0 --silver-fuzz-reach=false
// std-trust: builtin
#include <iostream>
#include <pork/annotations.hpp>

// Both continue and fallthrough run the step. Break skips it.
// rules: STN-170, SLV-138
// expect: silver: assuming output std::cout
int passes() {
  PORK_POST(int r, r == 2);
  int steps = 0;
  for (int i = 0; i < 4; std::cout << "step " << ++steps) {
    ++i;
    if (i == 1) continue;
    if (i == 3) break;
  }
  return steps;
}

// rules: STN-170, SLV-138
// expect: silver: assuming output std::cerr, output std::clog
int choice(bool flag) {
  PORK_POST(int r, r == (flag ? 2 : 20));
  int a = 0, b = 0;
  for (int i = 0; i < 2; flag ? std::cerr << ++a : std::clog << ++b)
    ++i;
  return a + 10 * b;
}

// rules: STN-170, SLV-138
// expect: silver: assuming output std::ostream&
void guarded(std::ostream& out, int d) {
  for (int i = 0; i < 2; d ? out << 16 / d : out << "none")
    ++i;
}

// rules: STN-170, SLV-138
// expect: stone: not silver: division by zero
void selected(int d) {
  for (int i = 0; i < 2; d ? std::cout << 1 : std::cerr << 16 / d)
    ++i;
}

// rules: STN-170, SLV-138
// expect: stone: not silver: division by zero
void after_continue(int d) {
  for (int i = 0; i < 1; std::cout << 8 / d) {
    ++i;
    continue;
  }
}

// rules: STN-170
// expect: not-stone: inserts a value of type
void invalid() {
  const char text[] = {'n'};
  for (int i = 0; i < 1; std::cout << text)
    ++i;
}
