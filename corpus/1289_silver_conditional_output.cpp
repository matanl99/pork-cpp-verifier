// pork-args: --silver
// std-trust: builtin
#include <iostream>
#include <pork/annotations.hpp>

// The postcondition checks both the condition and the selected operand.
// rules: STN-170, SLV-138
// expect: silver: assuming output std::cerr, output std::cout
int counted(bool first) {
  PORK_POST(int r, r == (first ? 210 : 101));
  int n = first ? 1 : 0;
  int left = 0;
  int right = 0;
  n++ ? (std::cout << "a" << ++left) : (std::cerr << ++right);
  return n * 100 + left * 10 + right;
}

// rules: STN-170, SLV-138
// expect: silver: assuming output std::ostream&
void guarded(std::ostream& out, int divisor) {
  divisor ? out << 64 / divisor : out << "none";
}

// rules: STN-170, SLV-138
// expect: stone: not silver: division by zero in 64 / divisor
// expect[esbmc]: stone: not silver: division by zero
void wrong_arm(int divisor) {
  divisor ? std::cout << 1 : std::cerr << 64 / divisor;
}

struct Label {};
std::ostream& operator<<(std::ostream&, const Label&);

// rules: STN-170
// expect: not-stone: calls 'operator<<' with no definition
void unknown(bool flag, const Label& label) {
  flag ? std::cout << label : std::cerr << 0;
}

// rules: STN-170
// expect: not-stone: local variable 'receiver'
void retained(bool flag) {
  auto& receiver = flag ? std::cout << 1 : std::cerr << 2;
  receiver << 3;
}

// rules: STN-170
// expect: not-stone: inserts a value of type
void unterminated(bool flag) {
  const char text[] = {'a', 'b'};
  flag ? std::cout << text : std::cerr << 0;
}

// Only the statement must be reachable, even if one arm never runs.
// rules: STN-170, SLV-138, SLV-52
// expect: silver: assuming output std::cerr, output std::cout
void constant_choice() {
  true ? std::cerr << 'a' : std::cout << 'b';
}

// rules: STN-170, SLV-138, SLV-52
// expect: silver: assuming output std::ostream&
void positive(std::ostream& out, int value) {
  PORK_PRE(value > 0);
  (value <= 0) ? out << 0 : out << 64 / value;
}
