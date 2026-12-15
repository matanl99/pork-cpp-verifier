#include "shapes.hpp"

// rules: STN-115
// expect: stone: assuming dispatch
unsigned forward(const Port& p) { return read(p); }

// rules: STN-115
// expect: stone
unsigned safe_forward(const Port& p) { return size_only(p); }
