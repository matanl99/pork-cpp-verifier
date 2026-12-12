// pork-args: --silver
//
// SLV-113: std::expected<T, E> ([expected.expected], [expected.void])
// and std::unexpected<E>. operator* and error() have the precondition
// has_value() or !has_value(); value() throws std::bad_expected_access when
// there is no value (SLV-43).

// std-trust: builtin
#include <exception>
#include <expected>
#include <string>

// rules: SLV-113
// expect: silver: assuming
std::expected<int, int> half(int x) {
  if (x % 2 != 0) return std::unexpected(x);
  return x / 2;
}

// The error is the odd number: x % 2 is not 0 there.
// rules: SLV-113
// expect: silver: assuming
int checked(int x) {
  auto r = half(x);
  if (!r.has_value()) return 10 / (r.error() % 2);
  return *r + 1;
}

// rules: SLV-113
// expect: stone: not silver: precondition of 'std::expected::operator*': has_value()
int unchecked(int x) {
  auto r = half(x);
  return *r;
}

// rules: SLV-113
// expect: stone: not silver: precondition of 'std::expected::error': !has_value()
int error_of_value(int x) {
  auto r = half(x);
  if (r) return r.error();
  return 0;
}

// rules: SLV-113
// expect: stone: not silver: std::expected::value throws std::bad_expected_access: !has_value()
int value_unchecked(int x) { return half(x).value(); }

// rules: SLV-113
// expect: silver: assuming
int value_caught(int x) {
  try {
    return half(x).value();
  } catch (const std::exception&) {
    return -1;
  }
}

// rules: SLV-113
// expect: silver: assuming
int with_default(int x) { return half(x).value_or(0); }

// rules: SLV-113
// expect: silver: assuming
int from_outside(const std::expected<int, int>& r) { return r.has_value() ? *r : r.error(); }

// rules: SLV-113
// expect: silver: assuming
int reassigned(int x) {
  auto r = half(x);
  r = std::unexpected(3);
  return 9 / r.error();
}

// rules: SLV-113
// expect: silver: assuming
std::expected<void, int> nonnegative(int x) {
  if (x < 0) return std::unexpected(x);
  return {};
}

// The error is negative: -1 / e does not overflow.
// rules: SLV-113
// expect: silver: assuming
int void_checked(int x) {
  auto r = nonnegative(x);
  if (!r) return -1 / r.error();
  return 0;
}

// rules: SLV-113
// expect: silver: assuming
std::expected<std::string, std::string> named(int x) {
  if (x < 0) return std::unexpected(std::string("negative"));
  return std::string("ok");
}

// rules: SLV-113
// expect: silver: assuming
unsigned long name_length(int x) {
  auto r = named(x);
  return r ? r->size() : r.error().size();
}

// A local reference to the value or the error (the object is a path, so the
// address is stable while the reference lives).
// rules: SLV-113
// expect: silver: assuming
int ref_checked(int x) {
  auto r = half(x);
  if (!r) {
    const auto& e = r.error();
    return 10 / (e % 2);
  }
  const auto& v = r.value();
  return v + 1;
}

// rules: SLV-113
// expect: stone: not silver: std::expected::value throws std::bad_expected_access: !has_value()
int ref_value_unchecked(int x) {
  auto r = half(x);
  const auto& v = r.value();
  return v;
}

// rules: SLV-113
// expect: stone: not silver: precondition of 'std::expected::operator*': has_value()
int ref_deref_unchecked(int x) {
  auto r = half(x);
  int& v = *r;
  v = 1;
  return v;
}

// rules: SLV-113
// expect: stone: not silver: precondition of 'std::expected::error': !has_value()
int ref_error_of_value(int x) {
  auto r = half(x);
  if (!r) return 0;
  const auto& e = r.error();
  return e;
}

// Writing through the reference changes the value.
// rules: SLV-113
// expect: silver: assuming
int ref_write(int x) {
  auto r = half(x);
  if (!r) return 0;
  int& v = *r;
  v = 7;
  return 70 / *r;
}

// Conversion between std::expected types: the value or the error converted.
// rules: SLV-113
// expect: silver: assuming
long widened(int x) {
  std::expected<long, long> w = half(x);
  if (!w) return 10 / (w.error() % 2);
  return *w * 3'000'000'000L;
}

// A value converted to a narrower type keeps the checks of the conversion
// (float to int out of range is undefined).
// rules: SLV-113
// expect: stone: not silver: float
int narrowed(double d) {
  std::expected<double, int> a = d;
  std::expected<int, int> b = a;
  return b.value_or(0);
}

// Assignment from another std::expected type.
// rules: SLV-113
// expect: silver: assuming
long reassigned_from_int(int x) {
  std::expected<long, int> w = 0L;
  if (x > 100) w = half(x);
  return w ? *w : 9 / w.error();
}
