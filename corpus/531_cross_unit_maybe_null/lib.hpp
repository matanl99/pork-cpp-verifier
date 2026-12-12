#pragma once
#include <array>
#include <memory>

struct Gauge {
  int level = 4;
};

// Defined in defs.cpp.
int level_or_zero(const Gauge* g);
void raise_if_any(Gauge* g);
int level_unchecked(const Gauge* g);
int level_through(const Gauge* g);
