// pork-args: --silver
//
// SLV-138: a std::ostream& parameter and a user inserter in Silver. The
// stream holds nothing; what is inserted is evaluated and proved as any
// expression, also inside a user inserter and through a call that passes
// the stream on.

#include <pork/annotations.hpp>

#include <iostream>
#include <print>

struct Point {
  int x;
  int y;
};

// rules: SLV-138
// expect: silver: assuming output std::ostream&
std::ostream& operator<<(std::ostream& out, const Point& p) { return out << '(' << p.x << ", " << p.y << ')'; }

// rules: SLV-138
// expect: silver: assuming output std::cout, output std::ostream&
void show(const Point& p) { std::cout << "at " << p << '\n'; }

struct Fraction {
  int num;
  int den;
};

// The inserter divides: a zero denominator is found there, and in every
// function that inserts a Fraction.
// rules: SLV-138
// expect: stone: not silver: division by zero in f.num / f.den
// expect[esbmc]: stone: not silver: arithmetic overflow on signed / at 606_silver_ostream_parameters.cpp:36
std::ostream& operator<<(std::ostream& out, const Fraction& f) { return out << f.num / f.den; }

// rules: SLV-138
// expect: stone: not silver: division by zero in f.num / f.den
// expect[esbmc]: stone: not silver: arithmetic overflow on signed / at 606_silver_ostream_parameters.cpp:36
void show_fraction(const Fraction& f) { std::cout << f << '\n'; }

// rules: SLV-138
// expect: silver: assuming output std::ostream&
void report(std::ostream& out, int total, int n) {
  PORK_PRE(n > 0);
  out << "mean " << total / n << '\n';
}

// rules: SLV-138
// expect: silver: assuming output std::cerr, output std::ostream&
void report_errors(int total) { report(std::cerr, total, 4); }

// rules: SLV-138
// expect: stone: not silver: arithmetic overflow on signed * in x * 2
// expect[esbmc]: stone: not silver: arithmetic overflow on signed *
void twice(std::ostream& out, int x) {
  out << x << ' ';
  out << x * 2 << '\n';
}

// rules: SLV-138
// expect: silver: assuming output std::ostream&, output std::println
void sum_line(std::ostream& out, short a, short b) { std::println(out, "{}", a + b); }

struct Segment {
  Point from;
  Point to;
};

// An inserter that uses another one.
// rules: SLV-138
// expect: silver: assuming output std::ostream&
std::ostream& operator<<(std::ostream& out, const Segment& s) { return out << s.from << " to " << s.to; }
