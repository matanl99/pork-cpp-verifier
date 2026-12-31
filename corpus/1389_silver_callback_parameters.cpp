// pork-args: --silver
//
// SLV-173, SLV-34: a callback parameter whose targets are not known is not
// translated, and the reason names the forms Silver proves.

// std-trust: builtin
#include <functional>

// rules: SLV-173
// expect: stone: not silver (not supported yet): Silver does not handle std::function parameter 'f' whose targets are not known yet: a call through it dispatches
int apply(const std::function<int(int)>& f, int a) { return f(a); }

// rules: SLV-173
// expect: stone: not silver (not supported yet): Silver does not handle std::function parameter 'f' whose targets are not known yet: a call through it dispatches
int apply_copy(std::function<int(int)> f, int a) { return f(a); }

// rules: SLV-173
// expect: stone: not silver (not supported yet): Silver does not handle function pointer parameter 'op' whose targets are not known (STN-234) yet; give the function internal linkage
int apply_open(int (*op)(int), int a) { return op(a); }

namespace {
// rules: SLV-173
// expect: stone: not silver (error): arithmetic overflow on signed *
int apply_known(int (*op)(int), int a) { return op(a); }
}  // namespace

// rules: SLV-173
// expect: silver
int halve(int x) { return x / 2; }

// rules: SLV-173
// expect: silver
int triple_small(int x) { return x > -1000 && x < 1000 ? 3 * x : 0; }

// rules: SLV-173
// expect: stone: not silver (error): arithmetic overflow on signed *
int square(int x) { return x * x; }

// rules: SLV-173
// expect: stone: not silver (error): arithmetic overflow on signed +
int both(int a) { return apply_known(halve, a) + apply_known(square, a); }

// rules: SLV-173
// expect: stone: not silver (not supported yet): Silver does not handle function pointer parameter 'op' of 'apply_open' whose targets are not known (STN-234) yet; give the function internal linkage
int open_caller(int a) { return apply_open(triple_small, a); }
