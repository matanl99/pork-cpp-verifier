// std-trust: builtin
// STN-20: a change of a local may stand inside a full expression when the
// name occurs nowhere else; an occurrence in another operand of a comma,
// &&, || or ?: does not count, as those operands are sequenced.
#include <iostream>

// rules: STN-20
// expect: stone: assuming output std::cout
void print_then_step() {
  int step = 0;
  (std::cout << ++step << '\n'), ++step;
  std::cout << step << '\n';
}

// rules: STN-20
// expect: stone: assuming output std::cout
void print_twice() {
  int step = 0;
  (std::cout << ++step << '\n'), (std::cout << step << '\n');
}

// rules: STN-20
// expect: stone
bool small_after_step(int start) {
  int n = start;
  return (++n > 0) && (n < 5);
}

// rules: STN-20
// expect: stone
bool either_way(int start) {
  int n = start;
  return (n == 0) || (++n > 3);
}

// --- Rejected ---

// The + does not sequence its operands.
// rules: STN-20
// expect: not-stone: side effect inside expression: ++ ('n' also occurs elsewhere in the expression)
int unsequenced_sum(int start) {
  int n = start;
  int both = ++n + n;
  return both;
}

// The comma is sequenced, but the + around it is not.
// rules: STN-20
// expect: not-stone: side effect inside expression: ++
int comma_under_plus(int start) {
  int n = start;
  int r = (++n, 1) + n;
  return r;
}
