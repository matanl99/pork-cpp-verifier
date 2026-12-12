// STN-62, STN-123: std::map::insert_or_assign and a const iterator as the
// position of erase.
//
// insert_or_assign(k, obj) inserts pair(k, obj) or assigns obj to the mapped
// value of an existing element (summaries/std.txt: writeAccess, so every
// loan into the map ends). Its result is a position in the map and holds
// nothing of the arguments, which may be temporaries. A const iterator may
// be copied as the position of erase on a container that is not const.
// std-trust: builtin
#include <map>
#include <memory>
#include <unordered_map>

struct Cell {
  int value = 5;
};
using Cells = std::map<int, std::unique_ptr<Cell>>;

// rules: STN-62
// expect: stone: assuming
int placed_with_literal_key(Cells& c) {
  auto placed = c.insert_or_assign(1, std::make_unique<Cell>());
  auto& owner = placed.first->second;
  return owner ? owner->value : 0;
}

// rules: STN-62
// expect: stone: assuming
int placed_pointer(Cells& c) {
  const int key = 2;
  const auto placed = c.insert_or_assign(key, std::make_unique<Cell>());
  const Cell* p = placed.first->second.get();
  return p != nullptr ? p->value : 0;
}

// rules: STN-62
// expect: stone: assuming
int placed_unordered(std::unordered_map<int, std::unique_ptr<Cell>>& c) {
  auto placed = c.insert_or_assign(3, std::make_unique<Cell>());
  auto& owner = placed.first->second;
  return owner ? owner->value : 0;
}

// rules: STN-62, STN-123
// expect: stone: assuming
int erased_by_const_iterator(Cells& c) {
  const auto it = c.find(1);
  if (it == c.end()) return 0;
  c.erase(it);
  return 1;
}

// ---- still rejected ------------------------------------------------------------

// The assignment ends what the old value held.
// rules: STN-62
// expect: not-stone: loans: changes 'c' while 'old' borrows
int old_value_across_assign(Cells& c) {
  auto placed = c.emplace(1, std::make_unique<Cell>());
  auto& owner = placed.first->second;
  if (!owner) return 0;
  const Cell& old = *owner;
  c.insert_or_assign(1, std::make_unique<Cell>());
  return old.value;
}

// rules: STN-62, STN-89
// expect: not-stone: loans: dereferences 'c[*].second', which may be empty
int placed_empty(Cells& c) {
  const auto placed = c.insert_or_assign(1, nullptr);
  return placed.first->second->value;
}

// rules: STN-62
// expect: not-stone: loans: changes 'c' while 'it' borrows
int used_after_erase(Cells& c) {
  const auto it = c.find(1);
  if (it == c.end()) return 0;
  c.erase(it);
  return it->first;
}

// rules: STN-62
// expect: not-stone: loans: the iterator argument of
int erased_from_other(Cells& c, Cells& d) {
  const auto it = d.find(1);
  if (it == d.end()) return 0;
  c.erase(it);
  return 1;
}

// A copy into a local still gives write access.
// rules: STN-123
// expect: not-stone: copy of a const
int copied_and_reset(Cells& c) {
  const auto it = c.find(1);
  if (it == c.end()) return 0;
  auto copy = it;
  copy->second.reset();
  return 1;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"placed_with_literal_key", [] { Cells c; return placed_with_literal_key(c) == 5 ? 0 : 1; }},
    {"placed_pointer", [] { Cells c; return placed_pointer(c) == 5 ? 0 : 1; }},
    {"placed_unordered", [] { std::unordered_map<int, std::unique_ptr<Cell>> c; return placed_unordered(c) == 5 ? 0 : 1; }},
    {"erased_by_const_iterator", [] { Cells c; c.emplace(1, nullptr); return erased_by_const_iterator(c) == 1 ? 0 : 1; }},
    {"old_value_across_assign", [] { Cells c; return old_value_across_assign(c) == 5 ? 0 : 1; }},
    {"placed_empty", [] { Cells c; return placed_empty(c) == 5 ? 0 : 1; }},
    {"used_after_erase", [] { Cells c; c.emplace(1, nullptr); return used_after_erase(c) == 1 ? 0 : 1; }},
    {"erased_from_other", [] { Cells c; Cells d; d.emplace(1, nullptr); return erased_from_other(c, d) == 1 ? 0 : 1; }},
    {"copied_and_reset", [] { Cells c; c.emplace(1, std::make_unique<Cell>()); return copied_and_reset(c) == 1 ? 0 : 1; }})
#endif
