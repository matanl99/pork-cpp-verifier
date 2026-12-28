// The owner inside a std::optional<std::unique_ptr<T>> has the state of
// the value the optional is made from or assigned.
// std-trust: builtin
#include <memory>
#include <optional>
#include <utility>

using Owner = std::unique_ptr<int>;
using MaybeOwner = std::optional<Owner>;

// rules: STN-175
// expect: stone: assuming
int built_from_made() {
  MaybeOwner x(std::make_unique<int>(3));
  return **x;
}

// rules: STN-175
// expect: stone: assuming
int built_from_local() {
  Owner p = std::make_unique<int>(4);
  MaybeOwner x(std::move(p));
  return **x;
}

// rules: STN-175
// expect: stone: assuming
int assigned_owner() {
  MaybeOwner x;
  x = std::make_unique<int>(3);
  return **x;
}

// rules: STN-175
// expect: stone: assuming
int assigned_optional() {
  MaybeOwner x(std::make_unique<int>(3));
  MaybeOwner y = std::move(x);
  x = MaybeOwner(std::make_unique<int>(5));
  return **x + **y;
}

// rules: STN-175
// expect: not-stone: may be empty
int built_from_empty() {
  Owner p;
  MaybeOwner x(std::move(p));
  return **x;
}

// rules: STN-175
// expect: not-stone: may be empty
int inner_moved_out() {
  MaybeOwner x(std::make_unique<int>(3));
  Owner y = std::move(*x);
  return **x + *y;
}

// rules: STN-175
// expect: not-stone: may be empty
int inner_reset() {
  MaybeOwner x(std::make_unique<int>(3));
  x->reset();
  return **x;
}

// rules: STN-175
// expect: not-stone: may be empty
int assigned_empty_owner() {
  MaybeOwner x(std::make_unique<int>(3));
  x = Owner{};
  return **x;
}

// rules: STN-175
// expect: not-stone: may be empty
int assigned_on_one_branch(bool b) {
  MaybeOwner x(Owner{});
  if (b) x = std::make_unique<int>(3);
  return **x;
}

void change(MaybeOwner& o);

// rules: STN-175
// expect: not-stone: may be empty
int changed_by_callee() {
  MaybeOwner x(std::make_unique<int>(3));
  change(x);
  return **x;
}
