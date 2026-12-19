// pork::stone on the declaration of a function template in one unit holds
// for its specializations defined in another (STN-45): `used` is
// instantiated here and there, `unused` only in b.cpp.

#include <pork/annotations.hpp>

template <class T>
PORK_STONE int used(T);
template <class T>
PORK_STONE int unused(T);

// rules: STN-45
// expect: not-stone: calls non-stone 'used<int>'
int call() { return used(1); }
