#define VALUE 0
#include "internal.hpp"

// rules: STN-94, SLV-6
// expect: stone: not silver: division by zero
int right() { return 12 / divisor(); }
