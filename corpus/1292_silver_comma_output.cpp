// pork-args: --silver --silver-eva=false --silver-hunt=0 --silver-fuzz-reach=false
// std-trust: builtin
#include <iostream>
#include <pork/annotations.hpp>

// rules: STN-170, SLV-138
// expect: silver: assuming output std::cout
int sequence() {
  PORK_POST(int r, r == 3);
  int n = 2;
  int count = 0;
  ((std::cout << 10 / n << ++count), n = 0);
  return n + 3 * count;
}

// rules: STN-170, SLV-138
// expect: silver: assuming output std::cerr, output std::cout
int selected(bool first) {
  PORK_POST(int r, r == (first ? 12 : 22));
  int a = 0, b = 0, n = 1;
  (first ? (std::cerr << ++a) : (std::cout << ++b)), n *= 2;
  return n + 10 * a + 20 * b;
}

// rules: STN-170, SLV-138, SLV-52
// expect: silver: assuming output std::ostream&
int constant(std::ostream& out, int d) {
  PORK_POST(int r, r == 2);
  int count = 0;
  (true ? out << 1 : out << 16 / d), count += 2;
  return count;
}

// rules: STN-170, SLV-138, SLV-108
// expect: stone: not silver: division by zero
int left(int divisor) {
  int n = 0;
  (std::cout << 32 / divisor), ++n;
  return n;
}

// rules: STN-170, SLV-138, SLV-108
// expect: stone: not silver: division by zero
int right(int divisor) {
  // expect-warning: the initialisation of 'n' has no effect
  int n = 0;
  (std::cout << 1), n = 32 / divisor;
  return n;
}

// rules: STN-170, SLV-138
// expect: silver: assuming output std::cerr, output std::cout
int nested(bool flag) {
  PORK_POST(int r, r == (flag ? 4 : 0));
  int n = 0;
  if (flag)
    std::cout << 1, ++n, std::cerr << 2, n *= 4;
  return n;
}

// rules: STN-170
// expect: not-stone
void unterminated() {
  const char bad[] = {'z'};
  int n = 0;
  (std::cerr << bad), ++n;
}

// rules: STN-170, SLV-138
// expect: silver: assuming output std::cout
int step() {
  PORK_POST(int r, r == 2);
  int n = 0;
  for (; n != 2; (std::cout << n), ++n) {}
  return n;
}

// rules: STN-170, SLV-138
// expect: stone: not silver: division by zero
void last(int d) {
  d = 0, std::cout << 1 / d;
}

// rules: STN-18
// expect: not-stone
int used() {
  int n = 0;
  return ((std::cout << 1), ++n);
}
