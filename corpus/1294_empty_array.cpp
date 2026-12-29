// std-trust: builtin
// pork-args: --silver
#include <array>
#include <cassert>

using NoSlots = std::array<int, 0>;

// rules: STN-15, SLV-79
// expect: silver: assuming std::array
void no_slots() {
  NoSlots slots;
  assert(slots.empty());
  assert(slots.size() == 0);
}

// rules: STN-15, SLV-134
// expect: silver: assuming std::array
void same_position() {
  std::array<unsigned, 0> codes;
  assert(codes.begin() == codes.end());
}

// rules: STN-15, SLV-79
// expect: stone: not silver: precondition of 'std::array::front': !empty()
int no_first() {
  NoSlots slots;
  return slots.front();
}

// rules: STN-15, STN-89
// expect: not-stone: loans: dereferences a pointer
int no_element() {
  NoSlots slots;
  return *slots.begin();
}

// rules: STN-15
// expect: not-stone: local variable 'slots' is not initialized
int nonempty() {
  std::array<int, 1> slots;
  return slots[0];
}

namespace app {
template <class T, unsigned N>
struct array {
  T value;
};

// rules: STN-15
// expect: not-stone: local variable 'slots' is not initialized
int unrelated_array() {
  array<int, 0> slots;
  return slots.value;
}
}
