// SLV-251: summary lines computed without the fatal-error path
// (`stack-nonfatal`, `inserted-nonfatal`) add that assumption; a line
// computed without operator new's call of the new handler
// (`stack-nonfatal-nohandler`) is not used, because this program names
// std::set_new_handler (in install, which is not analysed for the stack).
// Frames in 1476_stack_summary_conditions.frames, written by hand in
// clang's form; summary data in 1476_stack_summary_conditions.stack.txt;
// contracts in 1476_stack_summary_conditions.contracts.c.
// pork-args: --silver
#include <new>

#include <pork/annotations.hpp>

namespace pool {
PORK_TRUSTED int take(int x) noexcept;
PORK_TRUSTED int grab(int x) noexcept;
}  // namespace pool

// 16 + max(128, 8 + 0, 8 + 200).
// rules: SLV-251
// expect-stack: <= 224 bytes (frames from
// expect: silver: the fatal-error path is not taken
int borrow(int x) {
  return pool::take(x);
}

// rules: SLV-251
// expect-stack: unknown (the stack of _ZN4pool4grabEi is known only without a new handler, and the program uses std::set_new_handler)
// expect: silver: assuming the contract of pool::grab
int fetch(int x) {
  return pool::grab(x);
}

// 16 + max(128, 8 + 0): the inserted line is nonfatal too.
// rules: SLV-251
// expect-stack: <= 144 bytes (frames from
// expect: silver: assuming compiler-inserted calls use <= 0, the fatal-error path is not taken
void quiet() noexcept {}

// rules: SLV-251
// expect: not-stone: expression of type new_handler (CallExpr)
void install() {
  std::set_new_handler(quiet);
}
