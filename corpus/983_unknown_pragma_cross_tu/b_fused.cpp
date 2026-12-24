#pragma GCC optimize("fast-math")
#include "shared.hpp"
// rules: STN-251
// expect: not-stone: #pragma GCC optimize at
double fused(double a) { return shared(a, 3.0); }
