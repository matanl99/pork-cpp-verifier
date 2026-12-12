#include "panel.hpp"

namespace {
// Before the definition of Panel::LIMIT in this unit.
// rules: STN-94
// expect: stone
unsigned before_definition() { return Panel::LIMIT + 1; }
}  // namespace

const unsigned Panel::LIMIT = 12;

// rules: STN-94
// expect: stone
unsigned Panel::twice() const { return LIMIT * 2 + before_definition() + limit_plus(0); }
