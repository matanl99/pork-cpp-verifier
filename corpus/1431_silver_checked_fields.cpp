// pork-args: --silver
// std-trust: builtin
// SLV-19: a checked field result belongs to one receiver and one state.
// Each exit checks the new value, including the last slot and an engaged optional.
#include <array>
#include <optional>
#include <pork/annotations.hpp>

namespace checked_fields {

struct Item {
  int value{0};
  // rules: SLV-19
  // expect: silver
  bool valid() const { return value >= 0 && value <= 7; }
  // rules: SLV-19
  // expect: silver
  PORK_INVARIANT(valid());
};

struct Batch {
  std::array<Item, 3> items{};
  std::optional<Item> extra;
  int count{0};
  // rules: SLV-19
  // expect: silver: assuming type std::array
  PORK_INVARIANT(count >= 0 && count <= 3);
};

// rules: SLV-19, SLV-18
// expect: silver: assuming type std::array
void reset(Batch& b) {
  PORK_POST(void, b.count == 0);
  b.count = 0;
}

// rules: SLV-19, SLV-18
// expect: silver: assuming type std::array
int after_reset(Batch& b) {
  reset(b);
  return 7 - b.count;
}

// rules: SLV-19
// expect: stone: not silver: invariant of 'checked_fields::Item' inside
void damage_second(Batch& first, Batch& second) {
  first.count = 1;
  second.items[2].value = 8;
}

// rules: SLV-19
// expect: stone: not silver: invariant of 'checked_fields::Batch' on exit
void damage_outer(Batch& b) { b.count = 4; }

// rules: SLV-19
// expect: stone: not silver: invariant of 'checked_fields::Item' inside
Batch bad_result(Batch b) {
  if (b.extra) b.extra->value = -1;
  return b;
}

}  // namespace checked_fields
