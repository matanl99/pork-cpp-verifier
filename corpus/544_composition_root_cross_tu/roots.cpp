// STN-188: composition roots whose constructors are defined in services.cpp.
#include "ports.hpp"

// rules: STN-188
// expect: stone: assuming dispatch Source::take
int plain_root() {
  Counter in;
  Plain job(in);
  return job.run(1);
}

// rules: STN-188
// expect: not-stone: local variable of a composition root: the constructor of Primed uses 'in' other than to bind a reference field (STN-188)
int primed_root() {
  Counter in;
  Primed job(in);
  return job.run(1);
}

// rules: STN-188
// expect: not-stone: the constructor of a composition root has no definition in the analysed sources (STN-188)
int hidden_root() {
  Counter in;
  Hidden job(in);
  return job.run(1);
}
