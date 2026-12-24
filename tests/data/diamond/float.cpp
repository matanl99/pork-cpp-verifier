#include <pork/annotations.hpp>
float ref(float x){return x;}
PORK_EQUIVALENT(ref) float copy(float x){return x;}
PORK_EQUIVALENT(ref) float negate(float x){return -x;}
double zero(){return 0.0;}
PORK_EQUIVALENT(zero) double neg(){return -0.0;}
PORK_EQUIVALENT(ref) float plus(float x){return x+0.0f;}
