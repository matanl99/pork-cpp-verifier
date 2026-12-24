// pork-args: --silver
// std-trust: builtin
//
// SLV-176: a finding in a write of a chain `s << a << b << c` is at the
// line where the statement starts, whichever value of the chain it is in.
// The functions follow each other closely on purpose: a line counted per
// value would point into the next one.

#include <sstream>
#include <string>

// rules: SLV-176
// expect: stone: not silver (model limit): std::ostringstream may grow beyond 24 characters (raise --vector-growth) at 967_silver_stream_write_line.cpp:16
std::string third_value() {
  std::ostringstream s;
  s << 1234567890 << 1234567890 << 12345;
  return s.str();
}
// rules: SLV-176
// expect: stone: not silver (model limit): std::ostringstream may grow beyond 24 characters (raise --vector-growth) at 967_silver_stream_write_line.cpp:23
std::string fifth_value(const std::string& a) {
  std::ostringstream s;
  s << "ab" << 'c' << "de" << a
    << "0123456789"
    << '\n';
  return s.str();
}
// rules: SLV-176
// expect: silver: assuming
std::string fits() {
  std::ostringstream s;
  s << "0123456789" << 12345 << '\n';
  return s.str();
}
