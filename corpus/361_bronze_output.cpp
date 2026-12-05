// STN-170 (Bronze): en utskriftssats läser sina argument och skriver ingen av
// funktionens platser. Den har verkan utanför (BRZ-7), men ett PORK_DEPENDS-
// krav påverkas inte av det som skrivs ut.

#include <pork/annotations.hpp>

#include <iostream>
#include <print>

// rules: STN-170, BRZ-7
// expect: bronze: assuming output std::cout
int logged(int a, int b) {
  PORK_DEPENDS_RESULT(a);
  std::cout << "b = " << b << '\n';
  return a;
}

// rules: STN-170, BRZ-7
// expect: bronze: assuming output std::println
int logged_println(int a, int b) {
  PORK_DEPENDS_RESULT(a);
  std::println(stderr, "b = {}", b);
  return a;
}

// Utskriften gör inte resultatet beroende av b; additionen gör det.
// rules: STN-170, BRZ-1
// expect: stone: not bronze: the result depends on b, which PORK_DEPENDS does not allow
// expect-violation
int leaks(int a, int b) {
  PORK_DEPENDS_RESULT(a);
  std::cout << b << '\n';
  return a + b;
}

// En utskrift är ingen sats utan verkan; initieringen av x är det.
// rules: STN-170, BRZ-7
// expect: stone: not bronze: the initialisation of 'x' at line 43 has no effect
// expect-violation
int dead_store(int a) {
  PORK_DEPENDS_RESULT(a);
  // expect-warning: the initialisation of 'x' has no effect
  int x = a;
  std::cout << a << '\n';
  return a;
}

struct Age {
  int value;
};
// rules: STN-170
// expect: stone: assuming output std::ostream&
std::ostream& operator<<(std::ostream& out, const Age& g) { return out << g.value; }

// rules: STN-170, BRZ-7
// expect: bronze: assuming output std::cout, output std::ostream&
int print_age(const Age& g, int a) {
  PORK_DEPENDS_RESULT(a);
  std::cout << g << '\n';
  return a;
}
