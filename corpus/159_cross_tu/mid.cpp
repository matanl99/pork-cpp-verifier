// Calls of functions in defs.cpp, called in turn from callers.cpp: a chain
// through three units (STN-62).
#include "lib.hpp"

// rules: STN-62
// expect: stone: assuming
void touch_twice(std::vector<int>& v) {
  touch(v);
  touch(v);
}
