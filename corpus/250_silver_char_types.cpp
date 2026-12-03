// SLV-65: char8_t, char16_t, char32_t och wchar_t är heltalstyper med målets
// bredd och tecken ([basic.fundamental]); i C den heltalstyp som har samma,
// så befordran ([conv.prom]) blir densamma: char16_t och char8_t till int,
// char32_t till unsigned int, wchar_t (int på Linux) som int.
// pork-args: --silver
#include <climits>
#include <pork/annotations.hpp>

// char16_t + char16_t räknas i int: inget overflow.
// rules: SLV-65
// expect: silver
int add16(char16_t a, char16_t b) { return a + b; }

// char16_t * char16_t i int kan svämma över (65535 * 65535).
// rules: SLV-65
// expect: stone: not silver: arithmetic overflow
int mul16(char16_t a, char16_t b) { return a * b; }

// char32_t räknas i unsigned int: omslag, inget UB.
// rules: SLV-65
// expect: silver
char32_t add32(char32_t a, char32_t b) { return a + b; }

// wchar_t är int: overflow är UB.
// rules: SLV-65
// expect: stone: not silver: arithmetic overflow
int addw(wchar_t a, wchar_t b) { return a + b; }

// rules: SLV-65
// expect: silver
int addw_ok(wchar_t a, wchar_t b) {
  PORK_PRE(a >= 0 && a < 1000 && b >= 0 && b < 1000);
  return a + b;
}

// Literaler av alla slag.
// rules: SLV-65
// expect: silver
int literals(char8_t c) { return c + u8'a' + u'b' + static_cast<int>(U'c') + L'd'; }

// Ett tecken som index: char8_t är högst 255.
// rules: SLV-65
// expect: silver
int lookup(char8_t c) {
  int table[256] = {};
  table[c] = 1;
  return table[c];
}

// Ett tecken som divisor kan vara 0.
// rules: SLV-65
// expect: stone: not silver: division by zero
int divide(int a, char16_t c) { return a / c; }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"add16", [] { return add16(u'\xffff', u'\xffff') == 131070 ? 0 : 1; }},
    {"mul16", [] { return mul16(u'\xffff', u'\xffff') == 0 ? 0 : 1; }},
    {"add32", [] { return add32(U'\xffffffff', U'\x2') == U'\x1' ? 0 : 1; }},
    {"addw", [] { return addw(static_cast<wchar_t>(INT_MAX), L'\x1') == 0 ? 0 : 1; }},
    {"addw_ok", [] { return addw_ok(L'\x1', L'\x2') == 3 ? 0 : 1; }},
    {"literals", [] { return literals(u8'\0') == 97 + 98 + 99 + 100 ? 0 : 1; }},
    {"lookup", [] { return lookup(u8'\xff') == 1 ? 0 : 1; }},
    {"divide", [] { return divide(4, u'\0') == 0 ? 0 : 1; }})
#endif
