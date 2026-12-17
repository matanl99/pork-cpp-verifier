// pork-args: --silver
//
// SLV-18: a postcondition is proved with its checks at every return of the
// function (an implicit conversion, SLV-121; a signed operand of a
// comparison with unsigned, SLV-115). A caller assumes it with the same
// checks assumed, not checked: its result is arbitrary until the
// assumption, and a check there would fail for results the function never
// returns.
#include <pork/annotations.hpp>

// The character of a hexadecimal digit. In the postcondition c is
// converted to unsigned (`'0' + n` is unsigned): proved not negative here.
// rules: SLV-18, SLV-121
// expect: silver
char digit_char(unsigned n) {
  PORK_PRE(n < 16);
  PORK_POST(char c, n < 10 ? c == '0' + n : c == 'a' + n - 10);
  return static_cast<char>(n < 10 ? '0' + n : 'a' + n - 10);
}

// The call takes the contract; the conversion in it is assumed.
// rules: SLV-18, SLV-121
// expect: silver
char low_digit(unsigned b) {
  PORK_POST(char c, c >= '0' && c <= 'f');
  return digit_char(b & 15u);
}

// rules: SLV-18, SLV-115
// expect: silver
int first_slot(unsigned n) {
  PORK_PRE(n > 0);
  PORK_POST(int r, r < n);
  return 0;
}

// `r < n` converts r to unsigned, so the assumed check says r >= 0: the
// postcondition here follows from it.
// rules: SLV-18, SLV-115
// expect: silver
int slot_or_zero(unsigned n) {
  PORK_PRE(n > 0);
  PORK_POST(int r, r >= 0);
  return first_slot(n);
}

// The check stays in the function's own proof: for n >= 128 the result is
// negative, and its conversion in the postcondition is out of range.
// rules: SLV-18, SLV-121
// expect: stone: not silver (error): integer conversion out of range
// expect[esbmc]: stone: not silver (error): postcondition of 'byte_char'
char byte_char(unsigned n) {
  PORK_PRE(n < 256);
  PORK_POST(char c, c == n);
  return static_cast<char>(n);
}

// rules: SLV-18
// expect: stone: not silver (callee): relies on the unproven postcondition of 'byte_char'
char byte_char_twice(unsigned n) {
  PORK_PRE(n < 256);
  return byte_char(n);
}
