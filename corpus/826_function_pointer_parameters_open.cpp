// STN-234: a function pointer parameter of a function with external linkage.
// Another file may call it, so its targets are not known: the function
// requires a Stone function that does not throw, and every call pork sees
// is checked for it.

#include <pork/annotations.hpp>

#include <stdexcept>

namespace open_targets {

using Op = int (*)(int);

// rules: STN-234
// expect: stone
int half(int x) { return x / 2; }
// rules: STN-234
// expect: stone
int third(int x) { return x / 3; }
// rules: STN-234
// expect: stone: assuming throws std::invalid_argument
int checked(int x) {
  if (x < 0) throw std::invalid_argument("negative");
  return x;
}
// rules: STN-234
// expect: stone: assuming throws std::invalid_argument
int via_checked(int x) { return checked(x) + 1; }

namespace {
// rules: STN-223
// expect: stone
int twice(int x) { return x * 2; }
// A function of STN-223 assumes it knows every target.
// rules: STN-223
// expect: not-stone: 'op' is given 'op', and 'op' is a parameter of 'into_known', which another file may call with other functions
int apply_known(Op op, int x) { return op(x); }
}  // namespace

// rules: STN-234
// expect: stone: requires 'op' is a Stone function that does not throw
int apply(Op op, int x) {
  int r = op(x);
  return r;
}

// rules: STN-234
// expect: stone: requires 'op' is a Stone function that does not throw
int apply_twice(Op op, int x) {
  int a = op(x);
  int b = op(a);
  return b;
}

// Passed on to another open parameter.
// rules: STN-234
// expect: stone: requires 'op' is a Stone function that does not throw
int pass_on(Op op, int x) { return apply(op, x); }

// The call is code pork does not see: a side effect, as through a port.
// rules: STN-234
// expect: not-stone: side effect inside expression: call to 'op' (a function pointer parameter, STN-234) reaches a port (two calls
int in_expression(Op op, int x) { return op(x) + op(x + 1); }

// rules: STN-234
// expect: not-stone: 'op' is assigned in 'reassign', whose callers give it the function (call 'half' where it is chosen and 'op' where it is not)
int reassign(Op op, int x, bool small) {
  if (small) op = half;
  return op(x);
}

// The form the hint gives.
// rules: STN-234
// expect: stone: requires 'op' is a Stone function that does not throw
int reassign_as_hinted(Op op, int x, bool small) {
  if (small) return half(x);
  return op(x);
}

// A local copy is a use of 'op' as a value: the hint does not give it.
// rules: STN-234
// expect: not-stone: parameter 'op' has type Op: 'op' is used other than to be called or assigned the name of a function
int reassign_copy(Op op, int x, bool small) {
  Op f = op;
  if (small) f = half;
  return f(x);
}

// rules: STN-234
// expect: not-stone: passes 'op', whose targets are not known, to 'open_targets::(anonymous namespace)::apply_known'
int into_known(Op op, int x) { return apply_known(op, x); }

// rules: STN-234
// expect: stone
int use_half(int x) { return apply(half, x); }

// A function with internal linkage is a target too.
// rules: STN-234
// expect: stone
int use_twice(int x) { return apply(twice, x); }

// rules: STN-203, STN-234
// expect: stone
int use_local(int x) {
  Op f = third;
  if (x > 3) f = half;
  return apply(f, x);
}

// rules: STN-234
// expect: stone
int use_pass(int x) { return pass_on(third, x); }

// rules: STN-234
// expect: not-stone: gives 'open_targets::checked' to 'op' of 'open_targets::apply', which requires a Stone function that does not throw; 'open_targets::checked' throws std::invalid_argument
int use_checked(int x) { return apply(checked, x); }

// At any depth.
// rules: STN-234
// expect: not-stone: gives 'open_targets::via_checked' to 'op' of 'open_targets::apply', which requires a Stone function that does not throw; 'open_targets::checked' throws std::invalid_argument
int use_via_checked(int x) { return apply(via_checked, x); }

// rules: STN-234
// expect: not-stone: gives something other than the name of a function or a function pointer of the STN-203 form to 'op' of 'open_targets::apply'
int use_null(int x) { return apply(nullptr, x); }

// rules: STN-234
// expect: not-stone: gives something other than the name of a function or a function pointer of the STN-203 form to 'op' of 'open_targets::apply'
int use_lambda(int x) { return apply([](int v) { return v + 1; }, x); }

}  // namespace open_targets

namespace unnamed_parameter {
// A parameter without a name is named by its place.
// rules: STN-234
// expect: stone: requires parameter 1 is a Stone function that does not throw
int ignore(int (*)(int), int x) { return x; }

// rules: STN-83
// expect: stone: assuming throws std::invalid_argument
int throwing(int x) {
  if (x < 0) throw std::invalid_argument("negative");
  return x;
}

// rules: STN-234
// expect: not-stone: gives 'unnamed_parameter::throwing' to parameter 1 of 'unnamed_parameter::ignore', which requires a Stone function that does not throw
int use_ignore(int x) { return ignore(throwing, x); }
}  // namespace unnamed_parameter
