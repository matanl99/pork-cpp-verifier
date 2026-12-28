// STN-21: a copy into a by-value parameter is a read of its source,
// not a second call with a side effect, when the copy constructor only
// reads: std's, or one the compiler defines over such members.

// std-trust: builtin
#include <array>
#include <deque>
#include <optional>
#include <string>
#include <utility>
#include <vector>

struct Code {
  unsigned bits;
  int length;
};

// Copied by its own user-written constructor.
struct Counted {
  int v;
  // rules: STN-21
  // expect: stone
  explicit Counted(int x) : v(x) {}
  // rules: STN-21
  // expect: stone
  Counted(const Counted& o) : v(o.v) {}
};

// Defaulted copy, but a member with a user-written one.
struct Wrapped {
  Counted inner;
  int k;
};

// Defaulted copy over std members.
struct Bundle {
  Code head;
  std::vector<int> rest;
};

// rules: STN-21
// expect: stone
bool put_code(int& pos, Code c) {
  if (pos > 1000 || c.length > 1000 || c.length < 0) return false;
  pos += c.length;
  return true;
}

// rules: STN-21
// expect: stone
bool put_counted(int& pos, Counted c) {
  if (pos > 1000) return false;
  pos += 1;
  return c.v < pos;
}

// rules: STN-21
// expect: stone
bool put_wrapped(int& pos, Wrapped c) {
  if (pos > 1000) return false;
  pos += 1;
  return c.k < pos;
}

// rules: STN-21
// expect: stone: assuming std::vector
bool put_bundle(int& pos, Bundle b) {
  if (pos > 1000) return false;
  pos += 1;
  return b.rest.empty();
}

// rules: STN-21
// expect: stone: assuming std::vector
bool put_vector(int& pos, std::vector<int> v) {
  if (pos > 1000) return false;
  pos += 1;
  return v.empty();
}

// rules: STN-21
// expect: stone: assuming std::deque
bool put_deque(int& pos, std::deque<int> v) {
  if (pos > 1000) return false;
  pos += 1;
  return v.empty();
}

// rules: STN-21
// expect: stone: assuming std::basic_string
bool put_text(int& pos, std::string s) {
  if (pos > 1000) return false;
  pos += 1;
  return s.empty();
}

// rules: STN-21
// expect: stone: assuming std::optional
bool put_maybe(int& pos, std::optional<int> m) {
  if (pos > 1000) return false;
  pos += 1;
  return m.has_value();
}

// rules: STN-21
// expect: stone
bool not_code(int& pos, const Code& c) { return !put_code(pos, c); }

// rules: STN-21
// expect: stone
bool not_local_code(int& pos) {
  const Code c{1, 2};
  return !put_code(pos, c);
}

// rules: STN-21
// expect: stone: assuming std::vector
bool not_bundle(int& pos, const Bundle& b) { return !put_bundle(pos, b); }

// rules: STN-21
// expect: stone: assuming std::vector
bool not_vector(int& pos, const std::vector<int>& v) { return !put_vector(pos, v); }

// rules: STN-21
// expect: stone: assuming std::deque
bool not_deque(int& pos, const std::deque<int>& v) { return !put_deque(pos, v); }

// rules: STN-21
// expect: stone: assuming std::basic_string
bool not_text(int& pos, const std::string& s) { return !put_text(pos, s); }

// rules: STN-21
// expect: stone: assuming std::optional
bool not_maybe(int& pos, const std::optional<int>& m) { return !put_maybe(pos, m); }

// A user-written copy constructor is still a call.
// rules: STN-21
// expect: not-stone: two calls with side effects in one expression: 'put_counted' and 'Counted::Counted'
bool not_counted(int& pos, const Counted& c) { return !put_counted(pos, c); }

// So is a defaulted one that copies a member with a user-written one.
// rules: STN-21
// expect: not-stone: two calls with side effects in one expression: 'put_wrapped' and 'Wrapped::Wrapped'
bool not_wrapped(int& pos, const Wrapped& c) { return !put_wrapped(pos, c); }

// A move changes its source: still a call.
// rules: STN-21
// expect: not-stone: two calls with side effects in one expression: 'put_vector' and 'std::vector<int>::vector'
bool not_moved(int& pos, std::vector<int> v) { return !put_vector(pos, std::move(v)); }

// Two calls with side effects stay rejected.
// rules: STN-21
// expect: not-stone: two calls with side effects in one expression
int both(int& pos, const Code& c) { return put_code(pos, c) + put_code(pos, c); }

// Reading a value through an optional does not modify the optional.
// rules: STN-21
// expect: stone: assuming
bool put_present(int& pos, std::optional<Code> c) {
  if (!c.has_value()) return false;
  return !put_code(pos, *c);
}

// rules: STN-21
// expect: stone: assuming
bool put_value(int& pos, std::optional<Code> c) {
  if (!c) return false;
  return !put_code(pos, c.value());
}

// rules: STN-21
// expect: stone
Code next_code(int& pos) {
  ++pos;
  return Code{0, pos};
}

// rules: STN-21
// expect: stone: assuming
std::optional<Code> next_optional(int& pos) { return next_code(pos); }

// rules: STN-21
// expect: stone
bool put_length(int& pos, int length) {
  pos += length;
  return true;
}

// rules: STN-21
// expect: stone: assuming
bool put_arrow(int& pos, std::optional<Code> c) {
  if (!c) return false;
  return !put_length(pos, c->length);
}

// rules: STN-21
// expect: not-stone: side effect inside expression
std::optional<Code> two_updates(int& pos) {
  return next_code(pos = 2);
}

// rules: STN-57, STN-21
// expect: stone: assuming
std::string move_value(std::optional<std::string> o) { return std::move(o).value(); }

// rules: STN-57, STN-21
// expect: stone: assuming
std::string move_star(std::optional<std::string> o) { return *std::move(o); }

// rules: STN-57, STN-21
// expect: stone: assuming
std::string move_inner(std::optional<std::string> o) { return std::move(*o); }

// rules: STN-57
// expect: not-stone: used after std::move
bool reuse_optional(std::optional<std::string> o) {
  std::string s = std::move(*o);
  return o.has_value();
}

// std::move(o) moves o whole; o keeps whether it has a value (STN-101).
// rules: STN-57, STN-101
// expect: stone: assuming
bool reuse_after_value(std::optional<std::string> o) {
  std::string s = std::move(o).value();
  return o.has_value();
}

// rules: STN-57, STN-62
// expect: not-stone: borrows
std::string saved_payload(std::optional<std::string> o) {
  const auto* p = &*o;
  auto x = std::move(*o);
  return *p;
}

// rules: STN-57, STN-62
// expect: not-stone: borrows
std::string saved_optional(std::optional<std::string> o) {
  const auto* p = &o;
  auto x = std::move(*o);
  return **p;
}

#include <memory>
using OptionalOwner = std::optional<std::unique_ptr<int>>;
// rules: STN-90
// expect: stone: assuming
bool test_moved_owner(OptionalOwner v) {
  const auto* p = &*v;
  auto x = std::move(*v);
  return *p != nullptr;
}

// rules: STN-90
// expect: not-stone: empty
int read_moved_owner(OptionalOwner v) {
  const auto* p = &*v;
  auto x = std::move(*v);
  return **p;
}
