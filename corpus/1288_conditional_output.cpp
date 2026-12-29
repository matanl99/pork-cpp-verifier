// std-trust: builtin
#include <iostream>
#include <pork/annotations.hpp>
#include <string_view>

// rules: STN-170
// expect: stone: assuming output std::cout
void report(bool ready, int count) {
  ready ? std::cout << "count " << count : std::cout << "pending";
}

// rules: STN-170
// expect: stone: assuming output std::cerr, output std::cout
void choose(bool ok) {
  ok ? (std::cout << 'y') : (std::cerr << 'n');
}

// rules: STN-170
// expect: stone: assuming output std::ostream&
void into(std::ostream& out, bool first) {
  first ? out << 1 : out << 2;
}

// The choice changes the output, not the returned value.
// rules: STN-170, BRZ-7
// expect: bronze: assuming output std::cerr, output std::cout
int logged(bool flag, int value, int other) {
  PORK_DEPENDS_RESULT(value);
  flag ? (std::cout << other) : std::cerr << value;
  return value;
}

int missing();

// rules: STN-170, STN-23
// expect: not-stone: calls 'missing' with no definition
void unchecked_arm(bool ok) {
  ok ? std::cout << 1 : std::cout << missing();
}

// rules: STN-170, STN-23
// expect: not-stone: calls 'missing' with no definition
void unchecked_condition() {
  missing() ? std::cout << 1 : std::cout << 2;
}

// rules: STN-170
// expect: not-stone: inserts a value of type
void not_terminated(bool ok, std::string_view text) {
  ok ? std::cout << text.data() : std::cout << 'x';
}

// rules: STN-170
// expect: not-stone
void kept(bool ok) {
  std::ostream& ref = ok ? std::cout << 1 : std::cerr << 2;
  ref << 3;
}
