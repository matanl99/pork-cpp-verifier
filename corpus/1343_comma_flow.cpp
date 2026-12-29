// pork-args: --no-warnings
// std-trust: builtin
#include <iostream>
#include <sstream>
#include <pork/annotations.hpp>

// rules: BRZ-2, STN-170
// expect: bronze: assuming
int after(int x) {
  PORK_DEPENDS_RESULT(x);
  int n = 0;
  std::cout << n, n = x;
  return n;
}

// rules: BRZ-2
// expect: stone: not bronze: the result depends on x
// expect-violation
int omitted(int x) {
  PORK_DEPENDS_RESULT();
  int n = 0;
  std::cout << n, n = x;
  return n;
}

// rules: BRZ-2
// expect: bronze: assuming
int ordered(std::ostream& out, int x, int y) {
  PORK_DEPENDS(out, out, x);
  PORK_DEPENDS_RESULT(y);
  int n = x;
  out << n, n = y;
  return n;
}

// rules: BRZ-2
// expect: stone: not bronze: out depends on y
// expect-violation
void later(std::ostream& out, int x, int y) {
  PORK_DEPENDS(out, out, x);
  int n = x;
  (out << n, n = y), out << n;
}

// rules: BRZ-2
// expect: bronze: assuming
std::string collected(int x, int y) {
  PORK_DEPENDS_RESULT(x, y);
  std::ostringstream result;
  result << x, result << y;
  return result.str();
}

// rules: BRZ-2
// expect: stone: not bronze: the result depends on y
// expect-violation
std::string hidden(int x, int y) {
  PORK_DEPENDS_RESULT(x);
  std::ostringstream result;
  result << x, result << y;
  return result.str();
}

// rules: BRZ-2
// expect: bronze: assuming
int inserted(int x) {
  PORK_DEPENDS_RESULT(x);
  int n = 0;
  std::cout << n, std::cout << (n = x);
  return n;
}

// rules: BRZ-2
// expect: bronze: assuming
int loop(int x) {
  PORK_DEPENDS_RESULT(x);
  char divider[]{0, 0};
  int numbers[]{x, 1};
  for (int n : numbers) std::cout << divider << n, divider[0] = '|';
  return numbers[0];
}

int calls;
struct Token {};
// rules: STN-170
// expect: not-stone
std::ostream& operator<<(std::ostream& out, Token) {
  ++calls;
  return out;
}

// rules: STN-170
// expect: not-stone
void user_stream() {
  std::cout << Token{}, std::cout << 1;
}

// rules: STN-170
// expect: not-stone
void unknown(std::ostream* out) {
  *out << 1, std::cout << 2;
}

struct End {};
// rules: STN-21
// expect: not-stone
void operator,(std::ostream&, End) { ++calls; }

// rules: STN-21
// expect: not-stone
void overloaded() {
  std::cout << 1, End{};
}
