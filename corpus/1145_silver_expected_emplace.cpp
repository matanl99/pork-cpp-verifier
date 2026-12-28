// pork-args: --silver
// std-trust: builtin
//
// SLV-113: emplace(v) on a std::expected<T, E> destroys the value or the
// error and makes v the value; the result is the value
// ([expected.object.emplace]). emplace() of a std::expected<void, E>
// makes it hold a value. After it, error() has no error to give.

#include <expected>

// rules: SLV-113
// expect: silver: assuming
int value_after_emplace(const std::expected<int, int>& x) {
  std::expected<int, int> y = x;
  y.emplace(3);
  return *y;
}

// rules: SLV-113
// expect: silver: assuming
int result_is_the_value(const std::expected<int, int>& x) {
  std::expected<int, int> y = x;
  int v = y.emplace(4);
  return v;
}

// rules: SLV-113
// expect: silver: assuming
bool void_holds_a_value(const std::expected<void, int>& x) {
  std::expected<void, int> y = x;
  y.emplace();
  return y.has_value();
}

// rules: SLV-113
// expect: stone: not silver (error): precondition of 'std::expected::error': !has_value()
int error_after_emplace(const std::expected<int, int>& x) {
  std::expected<int, int> y = x;
  y.emplace(3);
  return y.error();
}
