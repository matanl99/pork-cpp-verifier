// pork-args: --silver
// SLV-38: ett gränssnittskontrakt som inte är Stone: implementationen är inte
// prövad mot det och blir inte silver (granskning av Silver 2026-12-04, SA6).
#include <pork/annotations.hpp>

int limit = 0;

struct IGauge {
  // rules: SLV-38
  // expect: silver
  virtual ~IGauge() = default;
  virtual int level() const = 0;
};

#pragma clang diagnostic ignored "-Wreturn-type"
// rules: SLV-38
// expect: not-stone: uses variable 'limit' with static storage
PORK_INTERFACE_CONTRACT int level(const IGauge& self) { PORK_POST(int r, r >= limit); }

struct Leaky final : IGauge {
  // rules: SLV-38
  // expect: stone: not silver: the interface contract 'level' is not stone or not translated: the implementation is not proved to keep it
  int level() const override { return -1; }
};

// rules: SLV-38
// expect: stone: not silver: no contract for 'IGauge::level (interface contract)'
int read(const IGauge& g) {
  int n = g.level();
  return n;
}
