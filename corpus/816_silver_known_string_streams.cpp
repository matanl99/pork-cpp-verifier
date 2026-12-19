// pork-args: --silver
// std-trust: builtin
//
// A local string stream whose every use is a read, a write or a query of
// SLV-176 is its text, two positions and its flags: the proof follows
// what is written and what is read.

#include <cassert>
#include <climits>
#include <sstream>
#include <string>

// rules: SLV-176
// expect: silver: assuming
int read_known_text() {
  std::istringstream s("42");
  int y = 0;
  s >> y;
  assert(y == 42);
  return y;
}

// rules: SLV-176
// expect: stone: not silver (error): assertion 'y != 42'
int read_known_text_wrong() {
  std::istringstream s("42");
  int y = 0;
  s >> y;
  assert(y != 42);
  return y;
}

// rules: SLV-176
// expect: silver: assuming
void write_known_text() {
  std::ostringstream s;
  s << 42;
  assert(s.str() == "42");
}

// rules: SLV-176
// expect: stone: not silver (error): assertion 's.str() != "42"'
void write_known_text_wrong() {
  std::ostringstream s;
  s << 42;
  assert(s.str() != "42");
}

// The last digit ends the text: eofbit, not failbit; the next read fails
// and leaves its target.
// rules: SLV-176
// expect: silver: assuming
void flags_at_end() {
  std::istringstream s("42");
  assert(s.good());
  int n = 0;
  s >> n;
  assert(s.eof() && !s.fail() && n == 42);
  s >> n;
  assert(s.fail() && n == 42);
}

// No digits: 0 and failbit.
// rules: SLV-176
// expect: silver: assuming
void no_digits() {
  std::istringstream s("x");
  int n = 5;
  s >> n;
  assert(s.fail() && !s.eof() && n == 0);
}

// rules: SLV-176
// expect: stone: not silver (error): assertion '!s.fail()'
void no_digits_wrong() {
  std::istringstream s("x");
  int n = 0;
  s >> n;
  assert(!s.fail());
}

// Out of range: the nearest limit and failbit.
// rules: SLV-176
// expect: silver: assuming
void out_of_range() {
  std::istringstream s(" -99999999999 7");
  int n = 0;
  s >> n;
  assert(s.fail() && n == INT_MIN);
}

// A sign alone is consumed, and no number follows.
// rules: SLV-176
// expect: silver: assuming
void sign_alone() {
  std::istringstream s("-");
  int n = 3;
  s >> n;
  assert(s.fail() && s.eof() && n == 0);
}

// Words, characters and lines.
// rules: SLV-176
// expect: silver: assuming
void words_and_lines() {
  std::istringstream s(" ab c,d");
  std::string w;
  char c = 0;
  s >> w >> c;
  assert(w == "ab" && c == 'c');
  std::string rest;
  std::getline(s, rest, ',');
  assert(rest.empty() && !s.eof());
  std::getline(s, rest);
  assert(rest == "d" && s.eof() && !s.fail());
}

// Any text from the caller: the proof covers all of them.
// rules: SLV-176
// expect: silver: assuming
int read_number(const std::string& t) {
  std::stringstream s(t);
  int x = 0;
  if (s >> x) return x;
  return -1;
}

// rules: SLV-176
// expect: stone: not silver (error): arithmetic overflow on signed + in x + 1
// expect[esbmc]: stone: not silver: arithmetic overflow on signed +
int read_number_plus_one(const std::string& t) {
  std::istringstream s(t);
  int x = 0;
  if (s >> x) return x + 1;
  return 0;
}

// rules: SLV-176
// expect: silver: assuming
std::string first_field(const std::string& t) {
  std::stringstream s(t);
  std::string x;
  std::getline(s, x, ',');
  return x;
}

// Written and read back, for every int (without a claim on the value:
// that one is slow to prove for all of them).
// rules: SLV-176
// expect: silver: assuming
int round_trip(int x) {
  std::stringstream s;
  s << x;
  int y = 0;
  s >> y;
  return y;
}

// rules: SLV-176
// expect: silver: assuming
void round_trip_known() {
  std::stringstream s;
  s << -2147483647 - 1 << ' ' << 4294967295u;
  int y = 0;
  long long z = 0;
  s >> y >> z;
  assert(y == INT_MIN && z == 4294967295ll && s.eof());
}

// The text given is written over from the start ([stringbuf.cons]).
// rules: SLV-176
// expect: silver: assuming
void written_over() {
  std::stringstream s("abcd");
  s << 7 << 'x';
  assert(s.str() == "7xcd");
}

// After a failed read nothing is written until clear().
// rules: SLV-176
// expect: silver: assuming
int reset_and_read() {
  std::stringstream s("x");
  int y = 0;
  s >> y;
  s << 5;
  assert(s.str() == "x");
  s.clear();
  s.str("42");
  s >> y;
  assert(y == 42);
  return y;
}

// str(t) keeps the flags.
// rules: SLV-176
// expect: silver: assuming
void replace_keeps_flags() {
  std::istringstream s("");
  int y = 0;
  s >> y;
  s.str("1");
  assert(s.fail());
}

// rules: SLV-176
// expect: silver: assuming
std::size_t view_of_text() {
  std::ostringstream s;
  s << -12;
  return s.view().size() == 3 ? 1u : 0u;
}

// rules: SLV-176
// expect: stone: not silver (model limit): std::ostringstream may grow beyond 24 characters (raise --vector-growth)
void past_the_model() {
  std::ostringstream s;
  s << 1234567890 << 1234567890 << 12345;
}
