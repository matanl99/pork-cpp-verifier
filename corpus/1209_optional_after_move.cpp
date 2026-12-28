// std-trust: builtin
#include <optional>
#include <string>
#include <utility>

// STN-101: a std::optional moved from whole keeps whether it has a value;
// has_value() and operator bool may ask, reset() and emplace() make it
// definite again. Its value is moved-from: reading it stays a use.

// rules: STN-101
// expect: stone: assuming
bool still_engaged() {
  std::optional<std::string> p{"text"};
  std::optional<std::string> o = std::move(p);
  return p.has_value() && o.has_value();
}

// rules: STN-101
// expect: stone: assuming
int tested_by_bool() {
  std::optional<std::string> p{"text"};
  auto o = std::move(p);
  if (p) return static_cast<int>(o->size());
  return 0;
}

// rules: STN-101
// expect: stone: assuming
bool reset_after_move() {
  std::optional<std::string> p{"text"};
  auto o = std::move(p);
  p.reset();
  return !p && o.has_value();
}

// rules: STN-101
// expect: stone: assuming
int emplace_after_move() {
  std::optional<std::string> p{"text"};
  auto o = std::move(p);
  p.emplace("other");
  return static_cast<int>(p->size() + o->size());
}

// rules: STN-101
// expect: not-stone: 'p' is used after std::move(p)
int value_after_move() {
  std::optional<std::string> p{"text"};
  auto o = std::move(p);
  if (p) return static_cast<int>(p->size());
  return 0;
}

// rules: STN-101
// expect: not-stone: 'p' is used after std::move(p)
int value_or_after_move() {
  std::optional<std::string> p{"text"};
  auto o = std::move(p);
  return static_cast<int>(p.value_or("x").size());
}

// rules: STN-101
// expect: not-stone: 'p' is used after std::move(p)
int emplace_from_moved_value() {
  std::optional<std::string> p{"text"};
  auto o = std::move(p);
  p.emplace(*p);
  return 0;
}

// rules: STN-101
// expect: not-stone: 's' is used after std::move(s)
int string_after_move() {
  std::string s{"text"};
  auto t = std::move(s);
  return static_cast<int>(s.size() + t.size());
}
