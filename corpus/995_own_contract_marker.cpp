// A project function that carries the annotation of one of pork's contract
// functions is not a contract function: only the ones pork's own annotation
// header declares are (STN-256). A call to the project's function is checked
// as any call, its body included.

#include <pork/annotations.hpp>

int counter = 0;

// rules: STN-22
// expect: not-stone
[[clang::annotate("pork::pre")]] void my_pre(bool c) {
  if (c) counter++;
}

// rules: STN-256, STN-23
// expect: not-stone
int twice(int x) {
  my_pre(x > 0);
  return 2 * x;
}

// rules: STN-22
// expect: not-stone
template <class T> [[clang::annotate("pork::unchanged")]] void my_unchanged(const T&) {
  counter++;
}

// rules: STN-256, STN-23
// expect: not-stone
int same(int x) {
  my_unchanged(x);
  return x;
}

// rules: STN-22
// expect: not-stone
[[clang::annotate("pork::loop_invariant")]] void my_invariant(bool) { counter = 0; }

// rules: STN-256, STN-23
// expect: not-stone
int sum(int n) {
  int s = 0;
  for (int i = 0; i < n && i < 100; ++i) {
    my_invariant(s >= 0);
    s += i;
  }
  return s;
}

// A body-less declaration: an unknown function.
[[clang::annotate("pork::post")]] void my_post(bool);

// rules: STN-256
// expect: not-stone
int third(int x) {
  my_post(x >= 0);
  return x / 3;
}

// A pure project function with the annotation is an ordinary Stone callee,
// and the call is not a precondition.
// rules: STN-1
// expect: stone
[[clang::annotate("pork::pre")]] void pure_pre(bool) {}

// rules: STN-256, STN-23
// expect: stone
// expect-warning: the call of 'pure_pre' has no effect
int halve(int x) { pure_pre(x >= 0); return x / 2; }

// Pork's own contract functions are still contracts.
// rules: STN-42
// expect: stone
int quarter(int x) {
  PORK_PRE(x >= 0);
  return x / 4;
}

// A project's explicit specialization of a contract function template is
// the project's own function with its own body, whatever annotation it
// inherits from pork's template.
namespace pork {
// rules: STN-22
// expect: not-stone
template <> constexpr void unchanged<long>(const long& v) noexcept {
  counter = static_cast<int>(v);
}
// rules: STN-22
// expect: not-stone
template <> constexpr void depends_result<long>(const long& v) noexcept {
  counter = static_cast<int>(v);
}
}  // namespace pork

// rules: STN-256, STN-23
// expect: not-stone
long keep(long x) {
  pork::unchanged(x);
  return x;
}

// rules: STN-256, STN-23
// expect: not-stone
long take(long x) {
  pork::depends_result(x);
  return x;
}

// A project's own declaration of pork's template (no annotation, no body)
// leaves pork's contract function as it is.
namespace pork {
template <typename... T>
constexpr void depends(const T&...) noexcept;
}  // namespace pork

// rules: BRZ-1
// expect: bronze
void requires_x(int& out, int x) {
  PORK_DEPENDS(out, x);
  out = x;
}
