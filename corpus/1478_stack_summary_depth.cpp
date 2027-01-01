// SLV-251: a summary line that counts a call cycle a bounded number of
// times (`stack-depth`) is used with the assumption of every `depth` line
// in the summary data, here the address form tools/stack_summary.py prints
// for a routine without a name. Frames in 1478_stack_summary_depth.frames,
// written by hand in clang's form; summary data in
// 1478_stack_summary_depth.stack.txt; contracts in
// 1478_stack_summary_depth.contracts.c.
// pork-args: --silver
#include <pork/annotations.hpp>

namespace heap {
PORK_TRUSTED int grow(int x) noexcept;
PORK_TRUSTED int shrink(int x) noexcept;
}  // namespace heap

// 16 + max(128, 8 + 0, 8 + 4528).
// rules: SLV-251
// expect-stack: <= 4552 bytes (frames from
// expect: silver: the call cycle through libc.so.6+0xa7b20 is at most 1 deep
int expand(int x) {
  return heap::grow(x);
}

// A plain line relies on no depth: no such assumption.
// 16 + max(128, 8 + 0, 8 + 64).
// rules: SLV-251
// expect-stack: <= 144 bytes (frames from
// expect: silver: assuming compiler-inserted calls use <= 0, stack of _ZN4heap6shrinkEi <= 64, the contract of heap::shrink
int reduce(int x) {
  return heap::shrink(x);
}
