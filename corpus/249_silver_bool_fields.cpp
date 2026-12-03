// SLV-64: ett bool-fält i indata (parameter, *this, element) har värdet 0 eller
// 1, som en bool-parameter: testramens godtyckliga struct ska inte ge fältet
// andra bitmönster (att skapa en bool med annat värde är UB, [basic.fundamental]).
// pork-args: --silver
#include <pork/annotations.hpp>

struct Flags {
  bool flag;
  int n;
};

// rules: SLV-64
// expect: silver
bool same_after_or(const Flags& s) {
  PORK_POST(bool r, r);
  return s.flag == (s.flag || false);
}

// rules: SLV-64
// expect: silver
int divide_by_flag(const Flags& s) { return s.flag ? 10 / (static_cast<int>(s.flag)) : 0; }

// rules: SLV-64
// expect: silver
int as_index(const Flags& s) {
  const int table[2] = {3, 4};
  return table[static_cast<int>(s.flag)];
}

struct Holder {
  Flags f[2];
  // rules: SLV-64
  // expect: silver
  int first_index() const {
    const int table[2] = {3, 4};
    return table[static_cast<int>(f[0].flag)];
  }
};

// Kontroll: en riktig division med noll fälls fortfarande.
// rules: SLV-64
// expect: stone: not silver: division by zero
int divide_by_not_flag(const Flags& s) { return 10 / static_cast<int>(!s.flag); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"same_after_or", [] { Flags s{true, 0}; return same_after_or(s) ? 0 : 1; }},
    {"divide_by_flag", [] { Flags s{true, 0}; return divide_by_flag(s) == 10 ? 0 : 1; }},
    {"as_index", [] { Flags s{true, 0}; return as_index(s) == 4 ? 0 : 1; }},
    {"Holder::first_index", [] { Holder h{{{false, 0}, {true, 0}}}; return h.first_index() == 3 ? 0 : 1; }},
    {"divide_by_not_flag", [] { Flags s{true, 0}; return divide_by_not_flag(s) == 10 ? 0 : 1; }})
#endif
