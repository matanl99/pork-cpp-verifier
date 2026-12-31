// pork-args: --silver
// std-trust: builtin
// SLV-43: a throw that the translation models for a standard-library call
// (std::vector::at, std::array::at, std::optional::value) in a called
// function, caught by a handler around every call that reaches it, is a
// form Silver does not handle yet, as an explicit throw is; not Silver
// on the strength of the handler alone. An unmatched handler, a second
// route without one, a noexcept function on the way and another check on
// the same line stay errors. Without a handler the exception leaves the
// function, so the path ends at the call.
#include <pork/annotations.hpp>

#include <array>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <vector>

// rules: SLV-43
// expect: stone: not silver (error): precondition of 'std::vector::at': index < size()
int element(const std::vector<int>& v, std::size_t i) {
  return v.at(i);
}

// rules: SLV-43
// expect: silver: assuming
int element_here(const std::vector<int>& v, std::size_t i) {
  try {
    return v.at(i);
  } catch (const std::out_of_range&) {
    return 0;
  }
}

// rules: SLV-43
// expect: stone: not silver (not supported yet): Silver does not handle a throw in 'element' that a handler in this function catches yet
int element_exact(const std::vector<int>& v, std::size_t i) {
  try {
    return element(v, i);
  } catch (const std::out_of_range&) {
    return 0;
  }
}

// rules: SLV-43
// expect: stone: not silver (not supported yet): Silver does not handle a throw in 'element' that a handler in this function catches yet
int element_base(const std::vector<int>& v, std::size_t i) {
  try {
    return element(v, i);
  } catch (const std::logic_error&) {
    return 0;
  }
}

// rules: SLV-43
// expect: stone: not silver (not supported yet): Silver does not handle a throw in 'element' that a handler in this function catches yet
int element_any(const std::vector<int>& v, std::size_t i) {
  try {
    return element(v, i);
  } catch (...) {
    return 0;
  }
}

// rules: SLV-43
// expect: stone: not silver (error): precondition of 'std::vector::at': index < size()
int element_unmatched(const std::vector<int>& v, std::size_t i) {
  try {
    return element(v, i);
  } catch (const std::invalid_argument&) {
    return 0;
  }
}

// An input that excludes the exception: nothing to catch.
// rules: SLV-43
// expect: silver: assuming
int element_in_range(const std::vector<int>& v, std::size_t i) {
  PORK_PRE(i < v.size());
  try {
    return element(v, i);
  } catch (const std::out_of_range&) {
    return 0;
  }
}

// rules: SLV-43
// expect: stone: not silver (error): precondition of 'std::vector::at': index < size()
int element_twice(const std::vector<int>& v, std::size_t i) {
  int r = 0;
  try {
    r = element(v, i);
  } catch (const std::out_of_range&) {
    r = 1;
  }
  return r + element(v, 0) % 2;
}

// rules: SLV-43
// expect: stone: not silver (error): precondition of 'std::vector::at': index < size()
int element_noexcept(const std::vector<int>& v, std::size_t i) noexcept {
  return element(v, i);
}

// rules: SLV-43
// expect: stone: not silver (error): precondition of 'std::vector::at': index < size()
int element_through_noexcept(const std::vector<int>& v, std::size_t i) {
  try {
    return element_noexcept(v, i);
  } catch (...) {
    return 0;
  }
}

// rules: SLV-43
// expect: stone: not silver (error): precondition of 'std::vector::at': index < size()
int element_plus(const std::vector<int>& v, std::size_t i) {
  return v.at(i) + 1;
}

// The overflow on the line of the caught call stays an error.
// rules: SLV-43
// expect: stone: not silver (error): arithmetic overflow on signed +
int element_plus_caught(const std::vector<int>& v, std::size_t i) {
  try {
    return element_plus(v, i);
  } catch (const std::out_of_range&) {
    return 0;
  }
}

// rules: SLV-43
// expect: stone: not silver (error): precondition of 'std::vector::at': index < size()
int element_spread(const std::vector<int>& v,
                   std::size_t i) {
  int r =
      v.at(
          i);
  return r;
}

// rules: SLV-43
// expect: stone: not silver (not supported yet): Silver does not handle a throw in 'element_spread' that a handler in this function catches yet
int element_spread_caught(const std::vector<int>& v, std::size_t i) {
  try {
    return element_spread(v, i);
  } catch (const std::exception&) {
    return 0;
  }
}

// rules: SLV-43
// expect: stone: not silver (error): precondition of 'std::array::at': index < size()
int slot(const std::array<int, 4>& a, std::size_t i) {
  return a.at(i);
}

// rules: SLV-43
// expect: stone: not silver (not supported yet): Silver does not handle a throw in 'slot' that a handler in this function catches yet
int slot_caught(const std::array<int, 4>& a, std::size_t i) {
  try {
    return slot(a, i);
  } catch (const std::out_of_range&) {
    return 0;
  }
}

// rules: SLV-43
// expect: stone: not silver (error): std::optional::value throws std::bad_optional_access: !has_value()
int held(const std::optional<int>& o) {
  return o.value();
}

// rules: SLV-43
// expect: silver: assuming
int held_here(const std::optional<int>& o) {
  try {
    return o.value();
  } catch (const std::bad_optional_access&) {
    return 0;
  }
}

// rules: SLV-43
// expect: stone: not silver (error): std::optional::value throws std::bad_optional_access: !has_value()
int held_middle(const std::optional<int>& o) {
  return held(o);
}

// rules: SLV-43
// expect: stone: not silver (not supported yet): Silver does not handle a throw in 'held' that a handler in this function catches yet
int held_exact(const std::optional<int>& o) {
  try {
    return held_middle(o);
  } catch (const std::bad_optional_access&) {
    return 0;
  }
}

// rules: SLV-43
// expect: stone: not silver (not supported yet): Silver does not handle a throw in 'held' that a handler in this function catches yet
int held_base(const std::optional<int>& o) {
  try {
    return held(o);
  } catch (const std::exception&) {
    return 0;
  }
}

// rules: SLV-43
// expect: stone: not silver (error): std::optional::value throws std::bad_optional_access: !has_value()
int held_unmatched(const std::optional<int>& o) {
  try {
    return held(o);
  } catch (const std::out_of_range&) {
    return 0;
  }
}

// rules: SLV-43
// expect: silver: assuming
int held_present(const std::optional<int>& o) {
  PORK_PRE(o.has_value());
  try {
    return held(o);
  } catch (const std::bad_optional_access&) {
    return 0;
  }
}
