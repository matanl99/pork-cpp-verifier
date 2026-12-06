// Bara för körningen (-DPORK_RUN): pork ser ingen definition av
// declared_only (ot_unknown i callers.cpp).
#ifdef PORK_RUN
#include "lib.hpp"
void declared_only(std::unique_ptr<int>& p) { p.reset(); }
#endif
