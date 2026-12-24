#include <cstdio>
#include <cmath>

int helper() asm("_Z5otherv");
// rules: STN-247
// expect: not-stone: function has an asm label
int helper() { return 1; }
// rules: STN-247
// expect: not-stone: calls function with an asm label
int use_asm() { return 10 / helper(); }
#pragma redefine_extname helper2 _Z5otherv
extern "C" int helper2();
// rules: STN-247
// expect: not-stone: calls function with an asm label
int use_pragma() { return 10 / helper2(); }
// rules: STN-247
// expect: stone: assuming output puts, std::abs
int standard(double x) { return std::abs(x) > 0 ? std::puts("ok") : 0; }
