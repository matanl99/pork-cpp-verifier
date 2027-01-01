// SLV-251: a throw runs the unwinder on top of the stack at the throw. The
// summary data (1477_stack_unwind.stack.txt) has `unwind 2048`; a throw
// expression counts R + I + U, and a call of a function without a body
// that the data marks `throws` (the built-in std::__throw_* family and
// operator new)
// counts R + its line + U. The frames are in 1477_stack_unwind.frames,
// written by hand in clang's form.
// pork-args: --silver
// std-trust: builtin
#include <array>
#include <memory>
#include <stdexcept>
#include <pork/annotations.hpp>

// 24 + max(128, 8 + 48 (the constructor), 8 + 32 (the destructor),
// 8 + 64 + 2048 (the throw)).
// rules: SLV-251
// expect-stack: <= 2144 bytes (frames from
// expect: silver: the unwinder uses <= 2048
int guarded(int x) {
  PORK_PRE(x >= 0 && x < 1000);
  if (x < 0) throw std::invalid_argument("negative");
  return x + 1;
}

// 8 + 8 + (std::array::at, inlined: 0) + 8 + 96 + 2048: at calls
// std::__throw_out_of_range_fmt, which throws.
// rules: SLV-251
// expect-stack: <= 2168 bytes (frames from
// expect: silver: stack of std::__throw_out_of_range_fmt <= 96, std::array::at, the unwinder uses <= 2048
int pick(const std::array<int, 4>& a, unsigned i) {
  PORK_PRE(i < 4);
  return a.at(i);
}

// No throw: the unwinder is not in the bound.
// rules: SLV-251
// expect-stack: <= 136 bytes (frames from
// expect: silver: assuming compiler-inserted calls use <= 64
int plain(int x) {
  PORK_PRE(x >= 0 && x < 1000);
  return x + 1;
}

// make_unique reaches operator new, which may throw std::bad_alloc:
// 8 + 8 + (make_unique, inlined: 0) + 8 + 200 + 2048.
// rules: SLV-251
// expect-stack: <= 2272 bytes (frames from
// expect: silver: the unwinder uses <= 2048
std::unique_ptr<int> mk(int x) {
  return std::make_unique<int>(x);
}
