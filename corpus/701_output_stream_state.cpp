// STN-170: the state queries of an output stream (good, fail, bad, eof, !,
// the conversion to bool) and flush() as a statement, on std::cout,
// std::cerr, std::clog and a std::ostream& parameter, so that a program can
// report a failed write. STN-171: the queries on std::cin. Other members
// stay rejected.
// std-trust: builtin

#include <iostream>

// rules: STN-170
// expect: stone: assuming output std::cout
int print_and_check() {
  std::cout << "ok\n";
  return std::cout.fail() ? 1 : 0;
}

// rules: STN-170
// expect: stone: assuming output std::cerr
bool warn(int code) {
  std::cerr << "error " << code << '\n';
  std::cerr.flush();
  return std::cerr.good();
}

// rules: STN-170
// expect: stone: assuming output std::clog
bool log_state() { return !std::clog || std::clog.bad() || std::clog.eof(); }

// rules: STN-170
// expect: stone: assuming output std::ostream&
int write_all(std::ostream& out, int n) {
  for (int i = 0; i < n; ++i) {
    out << i << ' ';
    if (!out) return 1;
  }
  out.flush();
  return static_cast<bool>(out) ? 0 : 2;
}

// rules: STN-170
// expect: stone: assuming output std::cout
int report_to_cout() { return write_all(std::cout, 3); }

// rules: STN-171
// expect: stone: assuming input std::cin
bool input_failed() { return std::cin.fail() || std::cin.eof(); }

// rules: STN-170
// expect: not-stone: calls 'clear' on output stream std::cout (STN-170: only <<, put, flush and the state queries)
void reset_cout() { std::cout.clear(); }

// rules: STN-170
// expect: not-stone: calls 'tie' on output stream std::ostream& (STN-170: only <<, put, flush and the state queries)
bool tied(std::ostream& out) { return out.tie() != nullptr; }
