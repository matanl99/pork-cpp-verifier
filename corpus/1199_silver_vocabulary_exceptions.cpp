// pork-args: --silver --no-warnings
// std-trust: builtin
// STN-175, SLV-43: the exceptions of the vocabulary types may be caught,
// and the throws of std::optional::value ([optional.observe]) and std::get
// of a std::variant ([variant.get]) leave for a handler that catches them.
#include <any>
#include <expected>
#include <optional>
#include <stdexcept>
#include <variant>

// rules: STN-175, SLV-43
// expect: silver: assuming
int value_or_minus_one(std::optional<int> o) {
  try {
    return o.value();
  } catch (const std::bad_optional_access&) {
    return -1;
  }
}

// rules: STN-175, SLV-43
// expect: silver: assuming
int held_int_or_minus_one(std::variant<int, long> v) {
  try {
    return std::get<int>(v);
  } catch (const std::bad_variant_access&) {
    return -1;
  }
}

// rules: STN-175, SLV-43
// expect: silver: assuming
int expected_or_minus_one(std::expected<int, int> x) {
  try {
    return x.value();
  } catch (const std::bad_expected_access<int>&) {
    return -1;
  }
}

// bad_expected_access<E> derives from bad_expected_access<void>.
// rules: STN-175, SLV-43
// expect: silver: assuming
int expected_by_base(std::expected<int, int> x) {
  try {
    return x.value();
  } catch (const std::bad_expected_access<void>&) {
    return -1;
  }
}

// rules: STN-175
// expect: stone: not silver (not supported): cannot translate to C: type std::any
int any_or_minus_one(const std::any& a) {
  try {
    return std::any_cast<int>(a);
  } catch (const std::bad_any_cast&) {
    return -1;
  }
}

// rules: STN-175
// expect: stone: not silver (not supported): cannot translate to C: type std::any
int any_by_base(const std::any& a) {
  try {
    return std::any_cast<int>(a);
  } catch (const std::bad_cast&) {
    return -1;
  }
}

// bad_optional_access is not a logic_error: the handler does not catch it.
// rules: SLV-43
// expect: stone: not silver: std::optional::value throws std::bad_optional_access: !has_value()
int wrong_handler(std::optional<int> o) {
  try {
    return o.value();
  } catch (const std::logic_error&) {
    return -1;
  }
}

// rules: SLV-43
// expect: stone: not silver: std::get throws std::bad_variant_access: !holds_alternative
int other_vocabulary_handler(std::variant<int, long> v) {
  try {
    return std::get<int>(v);
  } catch (const std::bad_optional_access&) {
    return -1;
  }
}

// operator* has a precondition; it throws nothing for a handler to catch.
// rules: SLV-14
// expect: stone: not silver: precondition of 'std::optional::operator*': has_value()
int star_is_not_caught(std::optional<int> o) {
  try {
    return *o;
  } catch (const std::exception&) {
    return -1;
  }
}

// rules: STN-175
// expect: not-stone: catches std::bad_optional_access by non-const reference
int by_mutable_reference(std::optional<int> o) {
  try {
    return o.value();
  } catch (std::bad_optional_access&) {
    return -1;
  }
}
