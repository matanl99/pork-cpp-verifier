// pork-args: --silver
//
// SLV-114: std::format to a std::string whose text is not modelled. The
// result is as long as the fixed text at least, within the string bound,
// and the assumption shows (`std::format result unknown`).

// std-trust: builtin
#include <format>
#include <string>

// rules: SLV-114
// expect: silver: assuming std::format, std::format result unknown
std::string label(int table, int column) { return std::format("t{} k{}", table, column); }

// The fixed text "id=" is there, so index 2 exists.
// rules: SLV-114
// expect: silver: assuming std::basic_string::operator[], std::format, std::format result unknown
char third(int id) { return std::format("id={}", id)[2]; }

// Nothing says the result is longer than the fixed text.
// rules: SLV-114
// expect: stone: not silver: precondition of 'std::string::operator[]': index <= size()
char past_fixed(int id) {
  std::string s = std::format("id={}", id);
  return s[4];
}

// The arguments are evaluated: the division is checked.
// rules: SLV-114
// expect: stone: not silver: division by zero
std::string ratio(unsigned a, unsigned b) { return std::format("{}", a / b); }

// rules: SLV-114
// expect: silver: assuming std::basic_string::size, std::format, std::format result unknown
unsigned long percent(double rate, const std::string& name) {
  return std::format("{}: {:.4f}%", name, rate).size();
}

// rules: SLV-114
// expect: stone: not silver: cannot translate to C: std::format with a dynamic width or precision
std::string padded(int x, int w) { return std::format("{:{}}", x, w); }

// rules: SLV-114
// expect: stone: not silver: cannot translate to C: std::format with more fixed text than the string bound
std::string long_text(int x) { return std::format("a fixed text that is long: {}", x); }
