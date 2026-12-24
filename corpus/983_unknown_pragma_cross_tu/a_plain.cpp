#include "shared.hpp"
// rules: STN-251
// expect: not-stone: calls non-stone 'shared'
double plain(double a) { return shared(a, 2.0); }
// rules: STN-251
// expect: stone
int untouched(int a) { return a + 1; }
