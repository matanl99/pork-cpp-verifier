// pork-args: --silver
//
// SLV-25: std::nullptr_t and std::monostate as alternatives of a
// std::variant (a JSON-like value). Each has one value: nullptr_t is read
// only as the null pointer, monostate only compared. std::get of either
// still requires that it is the active alternative, also when its value is
// only compared with nullptr.
// std-trust: builtin

#include <cstddef>
#include <variant>

using Json = std::variant<std::nullptr_t, bool, int>;

// rules: SLV-25
// expect: silver: assuming
int kind(const Json& j) {
  if (std::holds_alternative<std::nullptr_t>(j)) return 0;
  if (const bool* b = std::get_if<bool>(&j)) return *b ? 1 : 2;
  return 3;
}

// rules: SLV-25
// expect: silver: assuming
Json make(int k) {
  if (k == 0) return nullptr;
  if (k == 1) return true;
  return Json{k};
}

// rules: SLV-25
// expect: silver: assuming
int roundtrip(int k) { return kind(make(k)); }

// rules: SLV-25
// expect: silver: assuming
bool is_null(const Json& j) { return j.index() == 0 && std::get<0>(j) == nullptr; }

// The comparison is always true; the std::get before it is still checked.
// rules: SLV-25
// expect: stone: not silver: std::get throws std::bad_variant_access: !holds_alternative
int null_unchecked(const Json& j) { return std::get<std::nullptr_t>(j) == nullptr ? 1 : 0; }

// rules: SLV-25
// expect: silver: assuming
int reset_to_null(int k) {
  Json j = Json{k};
  j = nullptr;
  return j.index() == 0 ? 0 : 1 / (k - k);
}

// rules: SLV-25
// expect: stone: not silver: division by zero
int set_from_null(int k) {
  // expect-warning: the initialisation of 'j' has no effect
  Json j = nullptr;
  j = Json{k};
  return j.index() == 0 ? 0 : 10 / k;
}

struct Slot {
  std::variant<std::monostate, int> v;
};

// rules: SLV-25
// expect: silver: assuming
int slot_value(const Slot& s) { return s.v.index() == 0 ? 0 : std::get<int>(s.v); }

// rules: SLV-25
// expect: stone: not silver: std::get throws std::bad_variant_access: !holds_alternative
int slot_unchecked(const Slot& s) {
  static_cast<void>(std::get<std::monostate>(s.v));
  return 1;
}

// rules: SLV-25
// expect: stone: not silver: division by zero
int empty_slot(int k) {
  Slot s{};
  return s.v.index() == 0 ? 10 / k : 0;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"roundtrip", [] { return roundtrip(0) == 0 && roundtrip(1) == 1 && roundtrip(7) == 3 ? 0 : 1; }},
    {"is_null", [] { return is_null(Json{nullptr}) && !is_null(Json{3}) ? 0 : 1; }},
    {"reset_to_null", [] { return reset_to_null(5) == 0 ? 0 : 1; }},
    {"slot_value", [] { return slot_value(Slot{}) == 0 && slot_value(Slot{4}) == 4 ? 0 : 1; }})
#endif
