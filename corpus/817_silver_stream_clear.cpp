// pork-args: --silver
// std-trust: builtin
//
// clear() resets the state flags of a local stream (STN-231); Silver
// follows the flags of a string stream (SLV-176): clear() does not move
// the read position back.

#include <cassert>
#include <fstream>
#include <sstream>
#include <string>

// rules: STN-231, SLV-176
// expect: silver: assuming
void flags_and_clear() {
  std::istringstream s("42");
  assert(s.good());
  int n = 0;
  s >> n;
  assert(s.eof() && !s.fail());
  s >> n;
  assert(s.fail());
  s.clear();
  assert(s.good());
}

// At the end, the next read after clear() fails again.
// rules: STN-231, SLV-176
// expect: silver: assuming
void cleared_at_end() {
  std::istringstream s("42");
  int n = 0;
  s >> n >> n;
  s.clear();
  s >> n;
  assert(s.fail() && s.eof() && n == 42);
}

// The read goes on where it stopped.
// rules: STN-231, SLV-176
// expect: silver: assuming
char cleared_without_rewind() {
  std::istringstream s("1 x 3");
  int a = 0;
  int b = 0;
  s >> a >> b;
  s.clear();
  char c = 0;
  s >> c;
  assert(c == 'x');
  return c;
}

// rules: STN-231, SLV-176
// expect: stone: not silver (error): assertion '!s.fail()'
void failed_read_wrong() {
  std::istringstream s("x");
  int n = 0;
  s >> n;
  assert(!s.fail());
}

// A state argument, and a file: the flags are not followed (SLV-155).
// rules: STN-231, SLV-155
// expect: silver: assuming
void cleared_with_state(const std::string& path) {
  std::ifstream f(path);
  int n = 0;
  f >> n;
  f.clear();
  std::istringstream s("1");
  s.clear(std::ios::failbit);
}

// rules: STN-231
// expect: not-stone: side effect inside expression: 'clear' changes input stream 's'
int cleared_inside_expression() {
  std::istringstream s("1");
  return s.good() + (s.clear(), 0);
}
