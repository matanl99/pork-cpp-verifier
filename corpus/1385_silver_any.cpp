// pork-args: --silver
//
// SLV-235: std::any as a flag and a type tag. any_cast<T>(a) throws
// std::bad_any_cast for an empty any or another type, and otherwise gives
// any value of T.

// std-trust: builtin
#include <any>
#include <exception>
#include <typeinfo>

// rules: SLV-235
// expect: silver: assuming
bool holds(const std::any& a) { return a.has_value(); }

// rules: SLV-235
// expect: stone: not silver (error): std::any_cast throws std::bad_any_cast
int count_of(const std::any& a) { return std::any_cast<int>(a); }

// rules: SLV-235
// expect: silver: assuming
int count_or_zero(const std::any& a) {
  try {
    return std::any_cast<int>(a);
  } catch (const std::bad_any_cast&) {
    return 0;
  }
}

// has_value() does not prove the type: the cast still may throw.
// rules: SLV-235
// expect: stone: not silver (error): std::any_cast throws std::bad_any_cast
int half(const std::any& a) {
  if (!a.has_value()) return 0;
  return std::any_cast<int>(a) / 2;
}

// The value is any int: zero too.
// rules: SLV-235
// expect: stone: not silver (error): division by zero
int share(const std::any& a) {
  try {
    return 100 / std::any_cast<int>(a);
  } catch (const std::bad_cast&) {
    return 0;
  }
}

// rules: SLV-235
// expect: silver: assuming
double as_double(std::any a) {
  try {
    return std::any_cast<double>(a);
  } catch (const std::exception&) {
    return 0;
  }
}

// rules: SLV-235
// expect: stone: not silver (not supported yet): Silver does not handle std::any_cast of a pointer to std::any
const int* peek(const std::any& a) { return std::any_cast<int>(&a); }

// rules: SLV-235
// expect: stone: not silver (not supported yet): Silver does not handle call to trusted member function 'std::any::reset'
bool cleared(std::any& a) {
  a.reset();
  return a.has_value();
}
