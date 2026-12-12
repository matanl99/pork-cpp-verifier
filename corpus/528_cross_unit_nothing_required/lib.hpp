#pragma once
#include <memory>
#include <vector>

struct Item {
  int value = 7;
};
// An owner that starts empty and is filled by a function in another unit.
struct Slot {
  std::unique_ptr<Item> held;
};

// Defined in defs.cpp.
void fill(Slot& s, int v);
int read_slot(const Slot& s);
int read_unchecked(const Slot& s);
void pass_on(Slot& s);
void pass_on_unchecked(Slot& s);
