// pork-args: --silver
//
// assert(o) where o is a class with a conversion to bool (std::optional,
// std::unique_ptr, an own type). The libc macro writes the parentheses and
// the conversion around the argument, so the condition is the call of
// operator bool, not the object itself (which is no condition in C).
#include <cassert>
#include <memory>
#include <optional>

int counter = 0;

// rules: SLV-32
// expect: silver: assuming std::optional
int optional_lead(std::optional<int> o) { assert(o); return *o; }

// rules: SLV-32
// expect: silver: assuming std::optional
int optional_lead_parens(std::optional<int> o) { assert((o)); return *o; }

// rules: SLV-32
// expect: silver: assuming std::optional
int optional_negated(std::optional<int> o) { assert(!o); return 0; }

// rules: SLV-32
// expect: silver: assuming std::optional
int optional_and(std::optional<int> o, int x) { assert(o && x > 0); return *o / x; }

// rules: SLV-33
// expect: stone: not silver: assertion 'e' at 901_silver_assert_conversion.cpp:31
int optional_check_fails(std::optional<int> o) { assert(o); std::optional<int> e; assert(e); return *o; }

// rules: SLV-32
// expect: silver: assuming std::unique_ptr::operator bool, std::unique_ptr::operator*, type std::default_delete, type std::unique_ptr; requires non-empty 'p'
int unique_lead(const std::unique_ptr<int>& p) { assert(p); return *p; }

struct Flag {
  int v;
  // rules: SLV-32
  // expect: silver
  explicit operator bool() const { return v != 0; }
};

// rules: SLV-32
// expect: silver
int own_conversion_lead(Flag f) { assert(f); return 10 / f.v; }

struct GlobalFlag {
  // rules: STN-22
  // expect: not-stone: uses variable 'counter' with static storage
  explicit operator bool() const { return counter > 0; }
};

// rules: STN-49
// expect: not-stone: calls non-stone 'GlobalFlag::operator bool'
int own_conversion_not_stone(GlobalFlag g) { assert(g); return 1; }
