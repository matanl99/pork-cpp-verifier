// pork-args: --silver
#define VALUE 1
#include "internal.hpp"

// rules: STN-94, SLV-6
// expect: silver
int left() { return 12 / divisor(); }
