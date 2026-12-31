#include <functional>

// rules: STN-264
// expect: stone
long scaled(long x) { return x < 0 ? 0L : x; }

long no_definition(long x);

// rules: STN-199
// expect: not-stone: no definition in the analysed sources
std::function<long(long)> unrelated() {
  return [](long n) { return no_definition(n); };
}

short missing_target(short x);

// rules: STN-264
// expect: not-stone: no definition in the analysed sources
short bad_target(short x) { return missing_target(x); }
