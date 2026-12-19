// STN-131: a group whose branches only include headers that the file
// includes again right after it is no code chosen by the compiler only when
// the headers have an include guard or #pragma once. Without one, the
// header's text comes in twice in one branch and once in the other.

#ifdef __clang__
#include "guarded.hpp"
#endif
#include "guarded.hpp"

// rules: STN-131
// expect: stone
Wide doubled(const Wide w) { return w + w; }

#ifdef __clang__
#include "unguarded.hpp"
#endif
#include "unguarded.hpp"

// rules: STN-131
// expect: not-stone: uses 'Narrow', declared under a condition on __clang__
int widened(const Narrow n) { return n; }
