// pork-args: --silver --vector-bound 8 --vector-growth=0
//
// s.append(x) with one argument is s += x (SLV-35): a literal, a C string
// or another std::string, with the same check that the result fits.
// std-trust: builtin

#include <cassert>
#include <string>

// rules: SLV-35
// expect: silver: assuming
int appended_literal() {
  std::string s = "abc";
  s.append("de");
  assert(s.size() == 5 && s[4] == 'e');
  return 1;
}

// rules: SLV-35
// expect: stone: not silver (error): assertion
int appended_literal_wrong() {
  std::string s = "abc";
  s.append("de");
  assert(s.size() != 5);
  return 1;
}

// rules: SLV-35
// expect: silver: assuming
int appended_nothing() {
  std::string s = "abc";
  s.append("");
  assert(s == "abc");
  return 1;
}

// rules: SLV-35
// expect: silver: assuming
int appended_string() {
  std::string s = "ab";
  const std::string t = "cd";
  s.append(t);
  assert(s == "abcd" && t == "cd");
  return 1;
}

// Past the model's bound.
// rules: SLV-35
// expect: stone: not silver (model limit): std::string may grow beyond 8 elements (raise --vector-growth)
int appended_past_bound() {
  std::string s = "abcdefg";
  s.append("hi");
  return static_cast<int>(s.size());
}

// The reference append returns is not translated.
// rules: SLV-35
// expect: stone: not silver (not supported): cannot translate to C: local reference to std::basic_string<char>::append is not supported
int appended_reference() {
  std::string s = "ab";
  std::string& r = s.append("c");
  return static_cast<int>(r.size());
}

// Stone still sees the change through append.
// rules: SLV-35
// expect: not-stone: loans: changes 's' while 'c' borrows 's[*]'
int appended_while_borrowed() {
  std::string s = "abc";
  const char& c = s[0];
  s.append("de");
  return c;
}

// The returned reference borrows s.
// rules: SLV-35
// expect: not-stone: local reference 'r' may dangle (bound through a temporary)
int appended_to_temporary() {
  std::string& r = std::string("ab").append("c");
  return static_cast<int>(r.size());
}
