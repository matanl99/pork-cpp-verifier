// STN-89, STN-90, STN-121: emptiness of owners moved out of places whose
// state is not known, and of containers in a default-constructed object.
//
// A move out of a parameter, a field of one or an element into a local makes
// the local "may be empty"; it does not require the place non-empty at entry
// unless the function then needs the local non-empty (it dereferences it
// without a check). A default-constructed std container inside an object has
// no elements, so its elements are not marked empty, as for a container
// constructed on its own.
// std-trust: builtin
#include <array>
#include <memory>
#include <utility>
#include <vector>

struct Item {
  int value = 7;
};
using Items = std::vector<std::unique_ptr<Item>>;
struct Scene {
  Items items;
};
struct Holder {
  std::unique_ptr<Item> p;
};
struct Fixed {
  std::array<std::unique_ptr<Item>, 2> slots;
};
struct Mixed {
  std::unique_ptr<Item> p;
  Items items;
};

// rules: STN-1
// expect: stone
int value_of(const Item& it) { return it.value; }

// ---- moves out without a requirement ----------------------------------------

// rules: STN-90
// expect: stone: assuming
int move_out_checked(std::unique_ptr<Item>& p) {
  auto q = std::move(p);
  return q ? q->value : 0;
}

// rules: STN-90
// expect: stone: assuming
int move_element_out_and_erase(Items& v) {
  if (v.empty()) return 0;
  auto q = std::move(v[0]);
  v.erase(v.begin());
  return q ? q->value : 0;
}

// rules: STN-90
// expect: stone: assuming
int move_field_out(Holder& h) {
  auto q = std::move(h.p);
  return q ? q->value : 0;
}

// rules: STN-90
// expect: stone: assuming
int move_in_and_out(Items& v) {
  v.push_back(std::make_unique<Item>());
  auto q = std::move(v.back());
  v.pop_back();
  return q ? q->value : 0;
}

// Callers may pass an empty owner.
// rules: STN-90
// expect: stone: assuming
int pass_empty() {
  std::unique_ptr<Item> p;
  return move_out_checked(p);
}

// ---- the requirement stays where the local is needed non-empty -----------------

// rules: STN-89, STN-90
// expect: stone: requires non-empty 'p' (and all it holds)
int move_out_dereferenced(std::unique_ptr<Item>& p) {
  auto q = std::move(p);
  return q->value;
}

// rules: STN-89, STN-90
// expect: not-stone: loans: passes 'p', which may be empty, to 'move_out_dereferenced', which assumes it is not
int pass_empty_dereferenced() {
  std::unique_ptr<Item> p;
  return move_out_dereferenced(p);
}

// ---- containers in a default-constructed object ----------------------------------

// rules: STN-89, STN-121
// expect: stone: assuming
int local_scene_checked() {
  Scene s;
  s.items.push_back(std::make_unique<Item>());
  if (s.items.empty() || !s.items[0]) return 0;
  return value_of(*s.items[0]);
}

// rules: STN-89, STN-121
// expect: stone: assuming
int local_scene_pushed() {
  Scene s;
  s.items.push_back(std::make_unique<Item>());
  return s.items[0]->value;
}

// A default-initialized owner field is still empty.
// rules: STN-89, STN-121
// expect: not-stone: loans: dereferences 'm.p', which may be empty
int mixed_owner_field() {
  Mixed m;
  m.items.push_back(std::make_unique<Item>());
  return m.p->value;
}

// std::array has its elements from the start, default-initialized.
// rules: STN-89, STN-121
// expect: not-stone: loans: dereferences 'f.slots[*]', which may be empty
int fixed_slots() {
  Fixed f;
  return f.slots[0]->value;
}

// rules: STN-89, STN-122
// expect: not-stone: loans: dereferences 's.items[*]', which may be empty
int resized_scene() {
  Scene s;
  s.items.resize(2);
  return s.items[0]->value;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"move_out_checked", [] { std::unique_ptr<Item> p; return move_out_checked(p) == 0 ? 0 : 1; }},
    {"move_element_out_and_erase", [] { Items v; v.emplace_back(); return move_element_out_and_erase(v) == 0 ? 0 : 1; }},
    {"move_field_out", [] { Holder h; return move_field_out(h) == 0 ? 0 : 1; }},
    {"move_in_and_out", [] { Items v; return move_in_and_out(v) == 7 ? 0 : 1; }},
    {"pass_empty", [] { return pass_empty() == 0 ? 0 : 1; }},
    {"pass_empty_dereferenced", [] { return pass_empty_dereferenced() == 7 ? 0 : 1; }},
    {"local_scene_checked", [] { return local_scene_checked() == 7 ? 0 : 1; }},
    {"local_scene_pushed", [] { return local_scene_pushed() == 7 ? 0 : 1; }},
    {"mixed_owner_field", [] { return mixed_owner_field() == 7 ? 0 : 1; }},
    {"fixed_slots", [] { return fixed_slots() == 7 ? 0 : 1; }},
    {"resized_scene", [] { return resized_scene() == 7 ? 0 : 1; }})
#endif

// A generic caller cannot promise an engaged pointer to a callback.
template<class F>
// rules: STN-89
// expect: not-stone: Check the pointer before dereferencing it in the lambda at
int invoke_empty(F f) {
  std::unique_ptr<int> p;
  return f(std::move(p));
}

// rules: STN-89
// expect: not-stone: calls non-stone
int unchecked_callback() {
  return invoke_empty([](std::unique_ptr<int> p) { return *p; });
}
