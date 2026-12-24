// STN-170: a function of any name that returns the std::ostream& it was
// given follows the inserter's rule: it may return only that stream.
// std-trust: builtin

#include <iostream>
#include <sstream>
#include <string>

struct Point {
  int x;
  int y;
};

// rules: STN-170
// expect: stone: assuming output std::ostream&
std::ostream& print(std::ostream& os, const Point& p) { return os << p.x << "," << p.y; }

struct Shape {
  int w;
  // rules: STN-170
  // expect: stone: assuming output std::ostream&
  std::ostream& describe(std::ostream& out) const { return out << "w=" << w; }
};

// rules: STN-170
// expect: stone: assuming output std::cout, output std::ostream&
void to_cout(const Point& p) { print(std::cout, p); }

// rules: STN-170
// expect: stone: assuming output std::cerr, output std::ostream&
void to_cerr(const Shape& s) { s.describe(std::cerr); }

// rules: STN-170
// expect: stone: assuming output std::ostream&
std::string to_text(const Point& p) {
  std::ostringstream ss;
  print(ss, p);
  return ss.str();
}

// Only the stream parameter may be returned.
// rules: STN-170
// expect: not-stone: an inserter may only return its stream parameter
std::ostream& other_stream(std::ostream& os, int n) {
  os << n;
  return std::cout;
}

// With two stream parameters it is not said which one comes back.
// rules: STN-170
// expect: not-stone: return type std::ostream &
std::ostream& either(std::ostream& a, std::ostream& b) {
  b << 1;
  return a;
}

// The result is not kept.
// rules: STN-170
// expect: not-stone: local variable 'r' has type std::ostream &
void kept(const Point& p) {
  std::ostream& r = print(std::cout, p);
  r << 1;
}
