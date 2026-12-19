[[clang::annotate("pork::trusted")]] int trusted_in_t();
#include "shared.hpp"

// rules: STN-45
// expect: stone: assuming trusted_in_t
int trusted_user() { return trusted_in_t(); }
