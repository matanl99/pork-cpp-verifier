// STN-75: a built-in array of std::unique_ptr or std::shared_ptr is
// an owned array. Its elements are followed as c[*], as those of a
// std::array: a dereference of one not known non-empty is a requirement on
// a parameter and rejected on a local, and a loan through an element ends
// when the array changes. Elements of other non-trivially copyable types
// stay rejected.
// std-trust: builtin
#include <memory>
#include <string>
#include <utility>

struct Item {
  int value = 7;
};

using Slots = std::unique_ptr<Item>[2];
using Shared = std::shared_ptr<Item>[2];

struct Rack {
  std::unique_ptr<Item> slots[2];
};

// rules: STN-75
// expect: stone: assuming
int set_then_read(Slots& c) {
  c[0] = std::make_unique<Item>();
  const Item* p = c[0].get();
  return p != nullptr ? p->value : 0;
}

// As for a std::array, an assignment to one element does not make c[*]
// known non-empty: c[*] stands for every element.
// rules: STN-75, STN-89
// expect: not-stone: loans: dereferences 'c[*]', which may be empty
int local_set_then_read() {
  Slots c{};
  c[1] = std::make_unique<Item>();
  return c[1]->value;
}

// rules: STN-75
// expect: stone: assuming
int shared_read(Shared& c) {
  c[0] = std::make_shared<Item>();
  const Item* p = c[0].get();
  return p != nullptr ? p->value : 0;
}

// rules: STN-75, STN-89
// expect: stone: assuming std::unique_ptr::operator->, type std::default_delete, type std::unique_ptr; requires non-empty 'c[*]'
int deref_param(Slots& c) { return c[0]->value; }

// rules: STN-75, STN-89
// expect: stone: assuming std::unique_ptr::operator->, type std::default_delete, type std::unique_ptr; requires non-empty 'r.slots[*]'
int field(Rack& r) { return r.slots[0]->value; }

// rules: STN-75, STN-89
// expect: stone: assuming
int range_checked(Slots& c) {
  int s = 0;
  for (auto& e : c)
    if (e) s += e->value;
  return s;
}

// rules: STN-75, STN-89
// expect: not-stone: loans: dereferences 'c[*]', which may be empty
int local_default() {
  std::unique_ptr<Item> c[2];
  return c[0]->value;
}

// rules: STN-75, STN-89
// expect: not-stone: loans: dereferences 'c[*]', which may be empty
int moved_then_deref(Slots& c) {
  auto q = std::move(c[0]);
  return c[0]->value + q->value;
}

// rules: STN-75, STN-89
// expect: not-stone: loans: dereferences 'c[*]', which may be empty
int other_slot() {
  Slots c{};
  c[0] = std::make_unique<Item>();
  return c[1]->value;
}

// rules: STN-75, STN-121
// expect: not-stone: loans: changes 'c[*]' while 'p' borrows
int removed_then_read(Slots& c) {
  c[0] = std::make_unique<Item>();
  const Item* p = c[0].get();
  c[0] = nullptr;
  return p->value;
}

// rules: STN-75, STN-88, STN-236
// expect: not-stone: loans: dereferences 'c[*]', which may be empty
int shared_write(Shared& c) {
  c[0] = std::make_shared<Item>();
  c[0]->value = 1;
  return 0;
}

// rules: STN-75
// expect: not-stone: local variable 'names' has type std::string[2] (element type std::string is not trivially copyable)
int other_element_type() {
  std::string names[2];
  return static_cast<int>(names[0].size());
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"set_then_read", [] { Slots c{}; return set_then_read(c) == 7 ? 0 : 1; }},
    {"local_set_then_read", [] { return local_set_then_read() == 7 ? 0 : 1; }},
    {"shared_read", [] { Shared c{}; return shared_read(c) == 7 ? 0 : 1; }},
    {"deref_param", [] { Slots c{}; c[0] = std::make_unique<Item>(); return deref_param(c) == 7 ? 0 : 1; }},
    {"field", [] { Rack r{}; r.slots[0] = std::make_unique<Item>(); return field(r) == 7 ? 0 : 1; }},
    {"range_checked", [] { Slots c{}; return range_checked(c); }},
    {"local_default", [] { return local_default() == 7 ? 0 : 1; }},
    {"moved_then_deref", [] { Slots c{}; c[0] = std::make_unique<Item>(); return moved_then_deref(c) == 14 ? 0 : 1; }},
    {"other_slot", [] { return other_slot() == 7 ? 0 : 1; }},
    {"removed_then_read", [] { Slots c{}; return removed_then_read(c) == 7 ? 0 : 1; }},
    {"shared_write", [] { Shared c{}; return shared_write(c); }},
    {"other_element_type", [] { return other_element_type(); }})
#endif
