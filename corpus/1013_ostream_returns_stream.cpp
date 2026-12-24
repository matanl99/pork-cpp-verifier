// STN-170: a standard `<<` on a stream returns the stream, its left
// operand; it holds nothing of the text it writes. Returning it after
// writing a local string is no loan of that string.
// std-trust: builtin

#include <iostream>
#include <sstream>
#include <string>

struct Fraction {
  int num;
  int den;
};

// rules: STN-170
// expect: stone: assuming output std::ostream&
std::ostream& operator<<(std::ostream& os, const Fraction& f) {
  std::stringstream ss;
  ss << f.num << "/" << f.den;
  return os << ss.str();
}

struct Ratio {
  int num;
  int den;
};

// rules: STN-170
// expect: stone: assuming output std::ostream&
std::ostream& operator<<(std::ostream& os, const Ratio& r) {
  std::stringstream ss;
  ss << r.num << ":" << r.den;
  const std::string text = ss.str();
  return os << text;
}

struct Count {
  int n;
};

// rules: STN-170
// expect: stone: assuming output std::ostream&
std::ostream& operator<<(std::ostream& os, const Count& c) {
  std::string text = std::to_string(c.n);
  return os << text << " items, " << c.n;
}

// rules: STN-170
// expect: stone: assuming output std::ostream&
void show(std::ostream& os, const Fraction& f, const Ratio& r) { os << f << ' ' << r << '\n'; }
