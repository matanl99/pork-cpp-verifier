// STN-112: std::get_if<T>(&v) is null exactly when v does not hold T
// ([variant.get]). A test that v holds the alternative
// (holds_alternative<T>(v), v.index() == I, get_if<T>(&v) != nullptr), an
// emplace<T> or an assignment of exactly one alternative's type makes the
// pointer non-null while nothing may have changed v. A test of another
// alternative, of another variant, the false branch and a change since
// leave it maybe null.

// std-trust: builtin

#include <variant>

using V = std::variant<int, double>;

// rules: STN-112
// expect: stone: assuming
int held(const V& x) {
  if (!std::holds_alternative<int>(x)) return 0;
  return *std::get_if<int>(&x);
}

// rules: STN-112
// expect: stone: assuming
int by_index(const V& x) { return x.index() == 0 ? *std::get_if<int>(&x) : 0; }

// rules: STN-112
// expect: stone: assuming
int by_number(const V& x) { return x.index() != 1 ? 0 : static_cast<int>(*std::get_if<1>(&x)); }

// rules: STN-112
// expect: stone: assuming
int tested_pointer(const V& x) {
  if (std::get_if<int>(&x) == nullptr) return 0;
  return *std::get_if<int>(&x);
}

// rules: STN-112
// expect: stone: assuming
int emplaced(const V& x) {
  V y = x;
  y.emplace<int>(3);
  return *std::get_if<int>(&y);
}

// rules: STN-112
// expect: stone: assuming
int assigned(const V& x) {
  V y = x;
  y = 4;
  return *std::get_if<int>(&y);
}

// rules: STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int untested(const V& x) { return *std::get_if<int>(&x); }

// rules: STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int changed_since(const V& x) {
  V y = x;
  if (!std::holds_alternative<int>(y)) return 0;
  y = 2.5;
  return *std::get_if<int>(&y);
}

// rules: STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int other_alternative(const V& x) {
  if (!std::holds_alternative<int>(x)) return 0;
  return static_cast<int>(*std::get_if<double>(&x));
}

// rules: STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int false_branch(const V& x) { return x.index() != 0 ? *std::get_if<int>(&x) : 0; }

// rules: STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int other_variant(const V& x, const V& z) {
  if (!std::holds_alternative<int>(z)) return 0;
  return *std::get_if<int>(&x);
}

// rules: STN-112
// expect: stone: assuming
void set_double(V& v) { v = 1.5; }

// rules: STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int changed_by_call(V& x) {
  if (!std::holds_alternative<int>(x)) return 0;
  set_double(x);
  return *std::get_if<int>(&x);
}

// A char converts to long and to int alike: no exact alternative.
using W = std::variant<long, int>;

// rules: STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int converted(const W& w) {
  W y = w;
  y = 'c';
  return *std::get_if<int>(&y);
}
