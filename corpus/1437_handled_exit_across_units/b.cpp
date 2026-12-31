// The function a.cpp calls, with its declared exit.
#include <pork/annotations.hpp>
#include <stdexcept>

// rules: SLV-244
// expect: stone: assuming throws std::runtime_error
void check(bool fail) {
  PORK_THROWS_IF(std::runtime_error, true);
  if (fail) throw std::runtime_error("failed");
}
