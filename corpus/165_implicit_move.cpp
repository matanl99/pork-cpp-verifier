// En implicit flyttkonstruktor för över tomheten fält för fält (STN-89): det
// som var fullt i källan är fullt i det nya objektet, och en tom del får flyttas.

#include <memory>
#include <utility>

struct Owner {
  std::unique_ptr<int> value;
  // rules: STN-89
  // expect: stone: assuming
  explicit Owner(int i) : value(std::make_unique<int>(i)) {}
};

struct Agg {
  std::unique_ptr<int> value;
};

struct Two {
  std::unique_ptr<int> a;
  std::unique_ptr<int> b;
  // rules: STN-89
  // expect: stone: assuming
  explicit Two(int v) : a(std::make_unique<int>(v)) {}
};

struct Nested {
  Agg inner;
  int n = 0;
};

// rules: STN-89
// expect: stone: assuming
int move_owner(int v) {
  Owner source{v};
  Owner destination{std::move(source)};
  return *destination.value;
}

// rules: STN-89
// expect: stone: assuming
int move_owner_copy_init(int v) {
  Owner source{v};
  Owner destination = std::move(source);
  return *destination.value;
}

// rules: STN-89
// expect: stone: assuming
int move_aggregate(int v) {
  Agg s;
  s.value = std::make_unique<int>(v);
  Agg d{std::move(s)};
  return *d.value;
}

// rules: STN-89
// expect: stone: assuming
int move_checked(int v) {
  Owner s{v};
  if (!s.value) return 0;
  Owner d{std::move(s)};
  return *d.value;
}

// Den tomma delen b får flyttas; a är full.
// rules: STN-89
// expect: stone: assuming
int move_with_empty_part(int v) {
  Two t{v};
  Two d{std::move(t)};
  return *d.a;
}

// rules: STN-89
// expect: stone: assuming
int move_nested(int v) {
  Nested a;
  a.inner.value = std::make_unique<int>(v);
  Nested b{std::move(a)};
  return *b.inner.value;
}

// rules: STN-89
// expect: not-stone: loans: dereferences 'd.b', which may be empty
int move_empty_part_dereferenced(int v) {
  Two t{v};
  Two d{std::move(t)};
  return *d.b;
}

// rules: STN-89
// expect: not-stone: loans: dereferences 'd.value', which may be empty
int move_empty_source() {
  Agg s;
  Agg d{std::move(s)};
  return *d.value;
}

// rules: STN-89
// expect: not-stone: loans: dereferences 'd.value', which may be empty
int move_maybe_empty_source(bool b, int v) {
  Agg s;
  if (b) s.value = std::make_unique<int>(v);
  Agg d{std::move(s)};
  return *d.value;
}

// rules: STN-89
// expect: not-stone: loans: dereferences 'd.a', which may be empty
int move_after_reset(int v) {
  Two t{v};
  t.a.reset();
  Two d{std::move(t)};
  return *d.a;
}

// rules: STN-89
// expect: not-stone: loans: dereferences 'b.inner.value', which may be empty
int move_nested_empty() {
  Nested a;
  Nested b{std::move(a)};
  return *b.inner.value;
}

// En parameter antas full; anroparen kontrolleras mot det.
// rules: STN-89
// expect: stone: assuming
int move_parameter(Agg a) {
  Agg d{std::move(a)};
  return *d.value;
}

// rules: STN-89
// expect: not-stone: loans: passes 'a temporary', which may be empty, to 'move_parameter'
int pass_empty_to_move_parameter() {
  Agg a;
  return move_parameter(std::move(a));
}

// Implicit flyttilldelning: samma överföring.
// rules: STN-89
// expect: stone: assuming
int move_assign(int v) {
  Agg s;
  s.value = std::make_unique<int>(v);
  Agg d;
  bool was = static_cast<bool>(d.value);
  d = std::move(s);
  return *d.value + (was ? 1 : 0);
}

// rules: STN-89
// expect: stone: assuming
int move_assign_part(int v) {
  Two s{v};
  Two d{0};
  bool was = static_cast<bool>(d.b);
  d = std::move(s);
  return *d.a + (was ? 1 : 0);
}

// rules: STN-89
// expect: not-stone: loans: dereferences 'd.value', which may be empty
int move_assign_empty() {
  Agg s;
  Agg d;
  d.value = std::make_unique<int>(1);
  d = std::move(s);
  return *d.value;
}

// rules: STN-89
// expect: not-stone: loans: dereferences 'd.b', which may be empty
int move_assign_empty_part(int v) {
  Two s{v};
  Two d{0};
  d.b = std::make_unique<int>(1);
  d = std::move(s);
  return *d.b;
}
