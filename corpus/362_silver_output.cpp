// pork-args: --silver
//
// STN-170 (Silver): en utskriftssats har inget eget körtidsfel. I C blir den
// en utvärdering av argumenten, som bevisas som andra uttryck. Att skrivningen
// lyckas och inte kastar ingår i antagandet (pork kan inte veta om std kastar).

#include <pork/annotations.hpp>

#include <cstdio>
#include <iomanip>
#include <iostream>
#include <print>

// rules: STN-170
// expect: silver: assuming output std::clog
int area_logged(int w, int h) {
  PORK_PRE(w >= 0 && w <= 1000 && h >= 0 && h <= 1000);
  std::clog << "area " << w << 'x' << h << '\n';
  return w * h;
}

// rules: STN-170
// expect: silver: assuming output std::cout
void print_hex(unsigned v) { std::cout << std::hex << std::setw(8) << std::setfill('0') << v << std::dec << '\n'; }

// rules: STN-170
// expect: silver: assuming output std::println
void ratio(int x) {
  if (x != 0) std::println(stderr, "ratio {}", 100 / x);
}

// rules: STN-170
// expect: silver: assuming output std::clog
int caller(int w) {
  PORK_PRE(w >= 0 && w <= 1000);
  return area_logged(w, 2);
}

// --- argumenten bevisas ---

// rules: STN-170
// expect: stone: not silver: arithmetic overflow on signed * in w * h
// expect[esbmc]: stone: not silver: arithmetic overflow on signed *
void overflow(int w, int h) { std::cout << w * h << '\n'; }

// rules: STN-170
// expect: stone: not silver: division by zero in 100 / x
// expect[esbmc]: stone: not silver: division by zero
void divide(int x) { std::println("{}", 100 / x); }

// SLV-138: a std::ostream& parameter and a user inserter are translated;
// the stream itself holds nothing.
struct Age {
  int value;
};
// rules: STN-170, SLV-138
// expect: silver: assuming output std::ostream&
std::ostream& operator<<(std::ostream& out, const Age& g) { return out << g.value; }

// rules: STN-170, SLV-138
// expect: silver: assuming output std::cout, output std::ostream&
void print_age(const Age& g) { std::cout << g << '\n'; }

// std::println to std::cout is the evaluation of its arguments, as to
// stdout; so it is to a std::ostream& parameter (SLV-138).
// rules: STN-170
// expect: stone: not silver: arithmetic overflow on signed * in w * h
// expect[esbmc]: stone: not silver: arithmetic overflow on signed *
void area_to_cout(int w, int h) { std::println(std::cout, "{}", w * h); }

// rules: STN-170
// expect: silver: assuming output std::cerr, output std::println
void ratio_to_cerr(int x) {
  if (x != 0) std::println(std::cerr, "ratio {}", 100 / x);
}

// rules: STN-170, SLV-138
// expect: stone: not silver: arithmetic overflow on signed * in w * h
// expect[esbmc]: stone: not silver: arithmetic overflow on signed *
void area_to_os(std::ostream& out, int w, int h) { std::println(out, "{}", w * h); }
