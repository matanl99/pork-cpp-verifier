// STN-17: __builtin_memset, __builtin_memcpy and __builtin_memmove are the
// C library's memset, memcpy and memmove. They are allowed in the same
// forms, with the same conditions, and count as std::memset (memcpy,
// memmove).
// std-trust: builtin
#include <cstring>

struct Cell { char tag; long long amount; };
struct Flag { bool on; int level; };

// rules: STN-17
// expect: stone: assuming std::memset
Cell cleared(int amount) {
  Cell c;
  __builtin_memset(&c, 0, sizeof c);
  c.amount = amount;
  return c;
}

// rules: STN-17
// expect: stone: assuming std::memset
int cleared_array(int k) {
  int slots[3];
  __builtin_memset(slots, 0, sizeof slots);
  return slots[k % 3 < 0 ? 0 : k % 3];
}

// rules: STN-17
// expect: stone: assuming std::memcpy
Cell duplicated(const Cell& from) {
  Cell c;
  __builtin_memcpy(&c, &from, sizeof c);
  return c;
}

// rules: STN-17
// expect: stone: assuming std::memmove
Cell shifted(const Cell& from) {
  Cell c;
  __builtin_memmove(&c, &from, sizeof(Cell));
  return c;
}

// rules: STN-17
// expect: not-stone: memset over 'f' with a byte that may not be 0
int filled_flag(int k) {
  Flag f{};
  __builtin_memset(&f, 1, sizeof f);
  return f.on ? k : 0;
}

// rules: STN-17
// expect: not-stone: memset over something other than a whole local or reference parameter
long long part_cleared(int amount) {
  Cell c{};
  __builtin_memset(&c, 0, sizeof c.tag);
  return c.amount + amount;
}

// rules: STN-17
// expect: not-stone: memcpy from 'c' to itself
long long onto_itself(int amount) {
  Cell c{'a', amount};
  __builtin_memcpy(&c, &c, sizeof c);
  return c.amount;
}
