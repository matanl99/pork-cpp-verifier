// A formatted read as a statement, followed right away by an if that tests
// the same stream's state: the path where the stream has not failed is one
// where the read succeeded and assigned its target (STN-171).

// std-trust: builtin

#include <iostream>
#include <sstream>

// rules: STN-171
// expect: stone: assuming input std::cin
int not_stream() {
  int a;
  std::cin >> a;
  if (!std::cin) return 0;
  return a;
}

// rules: STN-171
// expect: stone: assuming input std::cin
int fail_query() {
  int a;
  std::cin >> a;
  if (std::cin.fail()) return 0;
  return a;
}

// Two reads, one test: failbit stays set after the first failure.
// rules: STN-171
// expect: stone: assuming input std::cin
int two_reads() {
  int a;
  int b;
  std::cin >> a;
  std::cin >> b;
  if (!std::cin) return 0;
  return a + b;
}

// rules: STN-171
// expect: stone: assuming input std::cin
int good_query() {
  int a;
  std::cin >> a;
  if (std::cin.good()) return a;
  return 0;
}

// rules: STN-171
// expect: stone: assuming input std::istream&
int from_parameter(std::istream& in) {
  double x;
  in >> x;
  if (!in) return 0;
  return static_cast<int>(x);
}

// rules: STN-171
// expect: stone: assuming std::allocator::allocator
int from_local() {
  std::istringstream s("4");
  int a;
  s >> a;
  if (!s) return 0;
  return a;
}

// rules: STN-171
// expect: stone: assuming input std::cin
int in_loop() {
  int sum = 0;
  for (int i = 0; i < 3; ++i) {
    int a;
    std::cin >> a;
    if (!std::cin) break;
    sum += a;
  }
  return sum;
}

// rules: STN-171
// expect: not-stone: local variable 'a' is read into before it is assigned, and used where the read may have failed
int used_on_failure() {
  int a;
  std::cin >> a;
  if (!std::cin) return a;
  return 0;
}

// rules: STN-171
// expect: not-stone: local variable 'a' is read into before it is assigned, and used where the read may have failed
int other_stream(std::istream& in) {
  int a;
  std::cin >> a;
  if (!in) return 0;
  return a;
}

// clear() resets the state the test would see.
// rules: STN-171
// expect: not-stone: local variable 'a' is read into before it is assigned, and used where the read may have failed
int cleared() {
  int a;
  std::cin >> a;
  std::cin.clear();
  if (!std::cin) return 0;
  return a;
}

// bad() and eof() do not say whether a read failed.
// rules: STN-171
// expect: not-stone: local variable 'a' is read into before it is assigned, and used where the read may have failed
int bad_query() {
  int a;
  std::cin >> a;
  if (std::cin.bad()) return 0;
  return a;
}

// rules: STN-171
// expect: not-stone: local variable 'a' is read into before it is assigned, and used where the read may have failed
int more_in_condition(int k) {
  int a;
  std::cin >> a;
  if (!std::cin || k > 0) return 0;
  return a;
}
