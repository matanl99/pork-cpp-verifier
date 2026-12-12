// STN-170, STN-171: std::cout, std::cerr and std::clog may be passed to
// a std::ostream& parameter of the program's own function, std::cin and a
// local input stream to a std::istream& parameter. The caller carries the
// standard stream's assumption; the callee is checked as before.
// std-trust: builtin
#include <iostream>
#include <sstream>
#include <string>

int lines_written = 0;

// rules: STN-170
// expect: stone: assuming output std::ostream&
void put_pair(std::ostream& out, int a, int b) { out << a << ' ' << b << '\n'; }

// rules: STN-171
// expect: stone: assuming input std::istream&
int take_number(std::istream& in) {
  int n = 0;
  in >> n;
  return n;
}

// rules: STN-170
// expect: stone: assuming output std::cout
void pair_to_console(int a) { put_pair(std::cout, a, a + 1); }

// rules: STN-170
// expect: stone: assuming output std::clog
void pair_to_log(int a) { put_pair(std::clog, a, a); }

// rules: STN-171
// expect: stone: assuming input std::cin
int number_from_console() { return take_number(std::cin); }

// rules: STN-171
// expect: stone: assuming
int number_from_text(const std::string& text) {
  std::istringstream in(text);
  const int first = take_number(in);
  return first * 10 + take_number(in);
}

// The callee is checked as before.
// rules: STN-17
// expect: not-stone: uses variable 'lines_written' with static storage
void counted(std::ostream& out) {
  out << '\n';
  ++lines_written;
}

// rules: STN-170
// expect: not-stone: calls non-stone 'counted'
void counted_to_console() { counted(std::cout); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"number_from_text", [] { return number_from_text("4 5") == 45 ? 0 : 1; }});
#endif
