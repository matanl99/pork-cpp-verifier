// STN-170 (P-53): std::print och std::println till en ström
// ([ostream.formatted.print]): std::cout, std::cerr, std::clog eller en
// std::ostream&-parameter, som för `<<`. Strömmen är ingen plats i
// programmets data; antagandena är strömmen och utskriften.

#include <iostream>
#include <ostream>
#include <print>
#include <sstream>
#include <string>

// rules: STN-170
// expect: stone: assuming output std::cout, output std::println
void println_cout(int n) { std::println(std::cout, "n = {}", n); }

// rules: STN-170
// expect: stone: assuming output std::cerr, output std::print
void print_cerr(int n) { std::print(std::cerr, "n = {}\n", n); }

// rules: STN-170
// expect: stone: assuming output std::clog, output std::println
void println_clog(const std::string& s) { std::println(std::clog, "{}", s); }

// rules: STN-170
// expect: stone: assuming output std::ostream&, output std::println
void println_os(std::ostream& out, int a, int b) { std::println(out, "{} {}", a, b); }

// Argumenten prövas som förut.
// rules: STN-170
// expect: not-stone: argument 3 of 'std::println' has type const char *
void c_string(const char* p) { std::println(std::cout, "{}", p); }

// En annan ström än standardströmmarna och en parameter.
// rules: STN-170
// expect: not-stone: local variable 's' has type std::ostringstream
void to_stringstream(int n) {
  std::ostringstream s;
  std::println(s, "{}", n);
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"println_cout", [] { println_cout(3); return 0; }},
    {"print_cerr", [] { print_cerr(4); return 0; }},
    {"println_clog", [] { println_clog("a string that is long enough to live on the heap"); return 0; }},
    {"println_os", [] { println_os(std::cout, 1, 2); return 0; }})
#endif
