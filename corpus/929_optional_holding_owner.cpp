// An engaged std::optional says nothing about an owner inside it. Engagement
// (STN-175) is tracked only for an optional whose value holds no owner.
#include <array>
#include <memory>
#include <optional>

struct Node {
  unsigned n;
};
using Owner = std::unique_ptr<Node>;

// rules: STN-175, STN-89
// expect: not-stone: loans: dereferences 'o[*]', which may be empty (line 17)
unsigned emplace_default() {
  std::optional<Owner> o;
  o.emplace();
  return (*o)->n;
}

// rules: STN-175, STN-89
// expect: not-stone: loans: dereferences 'o[*]', which may be empty (line 24)
unsigned emplace_null(std::optional<Owner>& o) {
  o.emplace(nullptr);
  return (*o)->n;
}

// rules: STN-175, STN-89
// expect: not-stone: loans: dereferences 'o[*]', which may be empty (line 32)
unsigned assign_empty_owner() {
  std::optional<Owner> o;
  o = Owner();
  return (*o)->n;
}

// rules: STN-175, STN-89
// expect: not-stone: loans: dereferences 'o[*]', which may be empty (line 40)
unsigned tested_then_read() {
  std::optional<Owner> o;
  o.emplace();
  if (o) return (*o)->n;
  return 0;
}

// rules: STN-175, STN-89
// expect: not-stone: loans: dereferences 'o[*]', which may be empty (line 49)
unsigned has_value_then_read() {
  std::optional<Owner> o;
  o.emplace();
  if (o.has_value()) return (*o)->n;
  return 0;
}

// rules: STN-175, STN-89
// expect: not-stone: loans: dereferences 'o[*][*]', which may be empty (line 58)
unsigned array_of_owners() {
  std::optional<std::array<Owner, 1>> o;
  o.emplace();
  return (*o)[0]->n;
}

struct Holder {
  Owner p;
  // rules: STN-89
  // expect: stone: assuming std::unique_ptr::operator->, type std::default_delete, type std::unique_ptr; requires non-empty 'this->p'
  unsigned get() const { return p->n; }
};

// rules: STN-175, STN-89
// expect: not-stone: loans: passes 'o[*].p', which may be empty, to 'Holder::get', which assumes it is not (line 73)
unsigned record_with_owner() {
  std::optional<Holder> o;
  o.emplace();
  return o->get();
}

// An optional of a plain value keeps its tracked engagement.
// rules: STN-175
// expect: stone: assuming std::optional::emplace, std::optional::operator*, std::optional::optional, std::optional::reset, type std::optional
int value_after_emplace() {
  // expect-warning: the initialisation of 'o' has no effect
  std::optional<int> o;
  // expect-warning: the assignment to 'o' has no effect
  o.reset();
  o.emplace(1);
  return *o;
}

#include <utility>
struct Slot {
  std::optional<int> value;

  // rules: STN-175
  // expect: stone: assuming std::exchange, type std::optional
  std::optional<int> take() { return std::exchange(value, std::nullopt); }

  // rules: STN-175
  // expect: not-stone: may be empty
  int read_after_take() {
    auto old = std::exchange(value, std::nullopt);
    return *value;
  }
};

// An empty argument must not acquire a non-empty entry requirement.
// rules: STN-175
// expect: stone: assuming
std::optional<int> take_empty(Slot& slot) {
  slot.value.reset();
  return slot.take();
}
