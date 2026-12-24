// pork-args: --silver
//
// SLV-133: when Silver finds a division that may fail in a function that
// divides by its own integer parameters, it proves the function again with a
// precondition on them, the weaker first (d != 0, then d > 0, which also rules
// out INT_MIN / -1). When that proof holds, the reason says which PORK_PRE
// would do it. The verdict stays as it is.

#include <pork/annotations.hpp>

namespace pretip {

// rules: SLV-133
// expect: stone: not silver: division by zero in total / parts at 591_silver_precondition_tip.cpp:17 (+1 more) (with PORK_PRE(parts > 0) the proof holds)
// expect[esbmc]: stone: not silver: arithmetic overflow on signed / at 591_silver_precondition_tip.cpp:17 (+1 more) (with PORK_PRE(parts > 0) the proof holds)
int share(int total, int parts) {
  return total / parts;
}

// rules: SLV-133
// expect: stone: not silver: division by zero in total % parts at 591_silver_precondition_tip.cpp:24 (+1 more) (with PORK_PRE(parts > 0) the proof holds)
// expect[esbmc]: stone: not silver: arithmetic overflow on modulus at 591_silver_precondition_tip.cpp:24 (+1 more) (with PORK_PRE(parts > 0) the proof holds)
int leftover(int total, int parts) {
  return total % parts;
}

// Unsigned: no overflow, so parts != 0 is enough.
// rules: SLV-133
// expect: stone: not silver: division by zero in total / parts at 591_silver_precondition_tip.cpp:32 (with PORK_PRE(parts != 0) the proof holds)
// expect[esbmc]: stone: not silver: division by zero at 591_silver_precondition_tip.cpp:32 (with PORK_PRE(parts != 0) the proof holds)
unsigned share_unsigned(unsigned total, unsigned parts) {
  return total / parts;
}

// A precondition on the divisor does not stop the product overflowing: no tip.
// rules: SLV-133
// expect: stone: not silver: division by zero in a / b at 591_silver_precondition_tip.cpp:40 (+3 more)
// expect[esbmc]: stone: not silver: arithmetic overflow on signed + at 591_silver_precondition_tip.cpp:40 (+3 more)
int ratio_and_product(int a, int b) {
  return a / b + a * b;
}

// The divisor is not the parameter as it came in: no tip.
// rules: SLV-133
// expect: stone: not silver: division by zero in 100u / steps at 591_silver_precondition_tip.cpp:49
// expect[esbmc]: stone: not silver: division by zero at 591_silver_precondition_tip.cpp:49
unsigned per_step(unsigned steps) {
  steps = steps - 1u;
  return 100u / steps;
}

// rules: SLV-133
// expect: silver
int share_checked(int total, int parts) {
  PORK_PRE(parts > 0);
  return total / parts;
}

// A tip that contradicts the precondition would be an empty proof: parts <
// 1 && parts > 0 holds for no input, and parts == 0 && parts != 0 neither.
// The tip is given only when the preconditions and it can hold together and
// the failing line is still reached.
// rules: SLV-133
// expect: stone: not silver: division by zero in total % parts at 591_silver_precondition_tip.cpp:68 (+1 more)
// expect[esbmc]: stone: not silver: arithmetic overflow on modulus at 591_silver_precondition_tip.cpp:68 (+1 more)
int below_one(int total, int parts) {
  PORK_PRE(parts < 1);
  return total % parts;
}

// rules: SLV-133
// expect: stone: not silver: division by zero in total / parts at 591_silver_precondition_tip.cpp:76
// expect[esbmc]: stone: not silver: division by zero at 591_silver_precondition_tip.cpp:76
int only_zero(int total, int parts) {
  PORK_PRE(parts == 0);
  return total / parts;
}

// A precondition that leaves room: the tip stands.
// rules: SLV-133
// expect: stone: not silver: division by zero in total / parts at 591_silver_precondition_tip.cpp:85 (+1 more) (with PORK_PRE(parts > 0) the proof holds)
// expect[esbmc]: stone: not silver: arithmetic overflow on signed / at 591_silver_precondition_tip.cpp:85 (+1 more) (with PORK_PRE(parts > 0) the proof holds)
int below_hundred(int total, int parts) {
  PORK_PRE(parts < 100);
  return total / parts;
}

// The elements of a parameter pack have no names of their own in C++ (in C
// they are t_pork0, t_pork1, ...), and a PORK_PRE in a template holds for
// every instance: no tip names them. esbmc's texts name no expression, so
// its two divisions are one finding, and so are its two overflows (SLV-145).
// rules: SLV-133
// expect: stone: not silver: division by zero in x / t_pork1 at 591_silver_precondition_tip.cpp:95 (+3 more)
// expect[esbmc]: stone: not silver: arithmetic overflow on signed / at 591_silver_precondition_tip.cpp:95 (+1 more)
template <class... T> int divide_all(int x, T... t) { return (x / ... / t); }
// rules: SLV-133
// expect: stone: not silver: division by zero in (x / t_pork1) / t_pork2 at 591_silver_precondition_tip.cpp:95
// expect[esbmc]: stone: not silver: division by zero at 591_silver_precondition_tip.cpp:95
int divide_some() { return divide_all(10, 2, 0); }

// Zero is ruled out and only INT_MIN / -1 is left: parts > 0 would leave
// no input, parts != -1 is the tip.
// rules: SLV-133
// expect: stone: not silver: arithmetic overflow on signed division in total / parts at 591_silver_precondition_tip.cpp:108 (with PORK_PRE(parts != -1) the proof holds)
// expect[esbmc]: stone: not silver: arithmetic overflow on signed / at 591_silver_precondition_tip.cpp:108 (with PORK_PRE(parts != -1) the proof holds)
int negative_share(int total, int parts) {
  PORK_PRE(parts < 0);
  return total / parts;
}

// rules: SLV-133
// expect: stone: not silver: result of signed mod is not representable in total % parts at 591_silver_precondition_tip.cpp:116 (with PORK_PRE(parts != -1) the proof holds)
// expect[esbmc]: stone: not silver: arithmetic overflow on modulus at 591_silver_precondition_tip.cpp:116 (with PORK_PRE(parts != -1) the proof holds)
int negative_leftover(int total, int parts) {
  PORK_PRE(parts < 0);
  return total % parts;
}

// Zero and -1 may both come, and nothing positive is left.
// rules: SLV-133
// expect: stone: not silver: division by zero in total / parts at 591_silver_precondition_tip.cpp:125 (+1 more) (with PORK_PRE(parts != 0 && parts != -1) the proof holds)
// expect[esbmc]: stone: not silver: arithmetic overflow on signed / at 591_silver_precondition_tip.cpp:125 (+1 more) (with PORK_PRE(parts != 0 && parts != -1) the proof holds)
int non_positive_share(int total, int parts) {
  PORK_PRE(parts <= 0);
  return total / parts;
}

}  // namespace pretip
