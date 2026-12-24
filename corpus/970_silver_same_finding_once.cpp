// pork-args: --silver --silver-timeout=30
// std-trust: builtin
//
// SLV-145: findings with the same text at the same line are one finding.
// Each value written to the stream is checked against its room with the
// same text; three of them can pass it, and the reason counts one.
//
// esbmc lists every finding in a second run, which takes about 15 s here;
// within the default 10 s only its first counterexample (the room) is left.

#include <sstream>
#include <string>

// The index is the first finding (an error comes before a finding of the
// model); the room of the stream is one more, not three.
// rules: SLV-145
// expect: stone: not silver (error): precondition of 'std::string::operator[]': index <= size() at 970_silver_same_finding_once.cpp:22 (prove it, or use at() to throw std::out_of_range instead) (+1 more)
char last_of_line(const std::string& a, const std::string& b, const std::string& c) {
  std::ostringstream out;
  out << "0123456789" << a << b << c;
  const std::string s = out.str();
  return s[30];
}

// Alone, the room of the stream is the reason, with nothing more.
// rules: SLV-145
// expect: stone: not silver (model limit): std::ostringstream may grow beyond 24 characters (raise --vector-growth) at 970_silver_same_finding_once.cpp:30;
std::string whole_line(const std::string& a, const std::string& b, const std::string& c) {
  std::ostringstream out;
  out << "0123456789" << a << b << c;
  return out.str();
}
