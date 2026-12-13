// pork-args: --silver
//
// A name in C++ may be a keyword in C: `restrict` (C99), `typeof` and
// `typeof_unqual` (C23). The translation renames them in the C program
// (`restrict_pork`), and a finding or a tip says the C++ name.

#include <pork/annotations.hpp>

namespace ckeys {

// rules: SLV-107
// expect: silver
int above(int restrict) { return restrict > 3 ? 1 : 0; }

// rules: SLV-107, SLV-133
// expect: stone: not silver: division by zero in total / restrict at 597_silver_c_keywords.cpp:19 (+1 more) (with PORK_PRE(restrict > 0) the proof holds)
// expect[esbmc]: stone: not silver: arithmetic overflow on signed / at 597_silver_c_keywords.cpp:19 (+1 more) (with PORK_PRE(restrict > 0) the proof holds)
int share(int total, int restrict) {
  return total / restrict;
}

// rules: SLV-107
// expect: stone: not silver: arithmetic overflow on signed * in typeof * 2 at 597_silver_c_keywords.cpp:26
// expect[esbmc]: stone: not silver: arithmetic overflow on signed * at 597_silver_c_keywords.cpp:26
int twice(int typeof) {
  int typeof_unqual = typeof * 2;
  return typeof_unqual > 10 ? 1 : 0;
}

struct Limits {
  int restrict;
  int typeof;
};

// rules: SLV-107
// expect: silver
int wider(Limits l) { return l.restrict > l.typeof ? 1 : 0; }

// rules: SLV-107
// expect: silver
int checked(int total, int restrict) {
  PORK_PRE(restrict > 0);
  return total / restrict;
}

}  // namespace ckeys
