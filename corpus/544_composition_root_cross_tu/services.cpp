// STN-188 across translation units: the constructors are judged here, and
// the roots in roots.cpp rely on that.
#include "ports.hpp"

// rules: STN-188
// expect: stone
Plain::Plain(Source& in) : in_(in) {}

// rules: STN-188
// expect: stone: assuming dispatch Source::take
int Plain::run(int x) {
  int v = in_.take();
  return v + x;
}

// rules: STN-188
// expect: stone: assuming dispatch Source::take
Primed::Primed(Source& in) : in_(in), first_(in.take()) {}

// rules: STN-188
// expect: stone: assuming dispatch Source::take
int Primed::run(int x) {
  int v = in_.take();
  return v + first_ + x;
}
