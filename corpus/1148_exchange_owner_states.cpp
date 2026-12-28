// std-trust: builtin
//
// STN-141: std::exchange(obj, v) on an owner moves obj's value into the
// result and v into obj ([utility.exchange]): the result holds what obj
// held, obj what v held, the owner inside an optional included.

#include <memory>
#include <optional>
#include <utility>

using Slot = std::optional<std::unique_ptr<int>>;
struct Holder { std::unique_ptr<int> p; };

// rules: STN-141
// expect: stone: assuming
int new_value_is_full() {
  auto p = std::make_unique<int>(1);
  auto old = std::exchange(p, std::make_unique<int>(2));
  return *p + *old;
}

// rules: STN-141
// expect: not-stone: dereferences 'p', which may be empty
int new_value_is_empty() {
  auto p = std::make_unique<int>(1);
  auto old = std::exchange(p, nullptr);
  return *p;
}

// rules: STN-141
// expect: not-stone: dereferences 'old', which may be empty
int old_value_was_empty() {
  std::unique_ptr<int> p;
  auto old = std::exchange(p, std::make_unique<int>(2));
  return *old;
}

// rules: STN-141, STN-175
// expect: stone: assuming
int optional_owner_both_full() {
  Slot x = Slot(std::make_unique<int>(3));
  Slot old = std::exchange(x, Slot(std::make_unique<int>(4)));
  return **x + **old;
}

// rules: STN-141, STN-175
// expect: not-stone: dereferences 'x[*]', which may be empty
int optional_owner_new_empty() {
  Slot x = Slot(std::make_unique<int>(3));
  Slot old = std::exchange(x, Slot(std::unique_ptr<int>()));
  return **x;
}

// rules: STN-141
// expect: stone: assuming
int moved_back() {
  auto p = std::make_unique<int>(1);
  auto old = std::exchange(p, std::unique_ptr<int>());
  auto none = std::exchange(p, std::move(old));
  if (none) return 0;
  return *p;
}

// rules: STN-141
// expect: stone: assuming
int struct_owner() {
  Holder h{std::make_unique<int>(1)};
  Holder old = std::exchange(h, Holder{std::make_unique<int>(2)});
  return *h.p + *old.p;
}

// rules: STN-141
// expect: not-stone: dereferences 'h.p', which may be empty
int field_emptied(Holder& h) {
  auto old = std::exchange(h.p, nullptr);
  return *h.p;
}
