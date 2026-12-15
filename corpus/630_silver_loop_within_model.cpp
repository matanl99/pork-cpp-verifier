// pork-args: --silver
//
// SLV-81: a loop whose bound pork cannot see but that ends within the
// model's sizes (whitespace skipped with four calls per round over a
// std::string field) is proved with the short pass, PORK_CAP + 1 rounds,
// instead of unrolled to --unwind. A finding in such a loop reads as
// before.
// std-trust: builtin

#include <cstddef>
#include <string>

struct Cursor {
  std::string s;
  std::size_t pos = 0;

  // rules: SLV-81
  // expect: silver: assuming
  bool take(char c) {
    if (pos >= s.size() || s[pos] != c) return false;
    ++pos;
    return true;
  }

  // rules: SLV-81
  // expect: silver: std::string size <= 16
  void space() {
    while (take(' ') || take('\t') || take('\r') || take('\n')) {
    }
  }

  // rules: SLV-81
  // expect: stone: not silver: arithmetic overflow
  int count_spaces(int start) {
    int n = start;
    while (take(' ')) ++n;
    return n;
  }
};

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"Cursor::space", [] { Cursor c{" \t\r\nx"}; c.space(); return c.pos == 4 ? 0 : 1; }},
    {"Cursor::count_spaces", [] { Cursor c{"  x"}; return c.count_spaces(0) == 2 ? 0 : 1; }})
#endif
