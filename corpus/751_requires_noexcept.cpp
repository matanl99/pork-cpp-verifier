// STN-213: a requires-expression and noexcept(e) are constant bools whose
// operands are unevaluated: nothing in them runs or is called.

#include <concepts>

// rules: STN-213
// expect: stone
int twice(int a) { return a > 1000 || a < -1000 ? 0 : 2 * a; }

// A type whose member has no definition: named only where it does not run.
struct Remote {
  int fetch();
};

// rules: STN-213
// expect: stone
bool adds_ints() { return requires(int x) { x + 1; }; }

// rules: STN-213
// expect: stone
bool doubles_to_int() { return requires(int x) { { twice(x) } -> std::same_as<int>; }; }

// The call in the operand does not run: Remote::fetch needs no definition.
// rules: STN-213
// expect: stone
bool fetch_is_noexcept(Remote& r) { return noexcept(r.fetch()); }

// rules: STN-213
// expect: stone
bool twice_is_noexcept() { return noexcept(twice(1)); }

template <class T>
// rules: STN-213
// expect: stone
int size_or_zero(const T& t) {
  if constexpr (requires { t.size(); }) return static_cast<int>(t.size());
  else return 0;
}

// rules: STN-213
// expect: stone
int size_of_int() { return size_or_zero(3); }

// rules: STN-213
// expect: not-stone: noexcept(e) whose unevaluated operand assigns, increments or decrements (STN-213)
int counts_nothing(int& a) { return noexcept(a++) ? a : 0; }

// rules: STN-213
// expect: not-stone: may be read before it is assigned
int reads_unset() {
  int x;
  return noexcept(x + 1) ? 1 : 0;
}

// rules: STN-1
// expect: stone
inline void set_one(int& v) { v = 1; }

// A call in the operand does not run, so it does not give a local its first
// value: the local is read uninitialized.
// rules: STN-213
// expect: not-stone: noexcept(e) whose unevaluated operand names a local without an initializer
int set_in_operand() {
  int x;
  const bool b = noexcept(set_one(x));
  return b ? x : 0;
}

// rules: STN-213
// expect: not-stone: noexcept(e) whose unevaluated operand names a local without an initializer or a lambda that captures by reference
int lambda_in_operand() {
  int x;
  const auto f = [&x] { x = 1; };
  const bool b = noexcept(f());
  return b ? x : 0;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"adds_ints", [] { return adds_ints() && doubles_to_int() ? 0 : 1; }},
               {"twice_is_noexcept", [] { return !twice_is_noexcept() ? 0 : 1; }},
               {"size_of_int", [] { return size_of_int() == 0 ? 0 : 1; }})
#endif
