// STN-251: a pragma that Stone does not know holds for the functions after
// it in its unit, also for an inline function from a header that another
// unit sees without the pragma: which copy the linker keeps is not known.
#pragma once
// rules: STN-251
// expect: not-stone: #pragma GCC optimize at
inline double shared(double a, double b) { return a * b + 1.0; }
