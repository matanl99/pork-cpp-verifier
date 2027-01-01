// SLV-257: std::async with the policy std::launch::async written out runs
// its task on a new thread, never on the caller's stack: a thread line with
// the `async` line of the summary data (1024 here), and on the caller the
// library's part, the `async-caller` line (256), for the call and for the
// get(), wait() and destruction of its future. Frames in
// 1459_stack_async.frames, written by hand in clang's form.
// pork-args: --silver --unwind=12 --stack-limit=1K --thread-stack=2K
#include <future>
#include <pork/annotations.hpp>

// rules: SLV-257
// expect-stack: <= 136 bytes (frames from
// expect: silver: assuming compiler-inserted calls use <= 64
int leaf(int n) { return n & 7; }

// rules: SLV-256
// expect-stack: <= 1352 bytes (frames from
// expect: stone: not silver (stack limit): stack bound 1352 bytes exceeds --stack-limit 1024
int big(int k) {
  PORK_PRE(0 <= k && k < 299);
  int scratch[300] = {};
  scratch[k] = 1;
  return scratch[k] + scratch[k + 1];
}

// 72 + 8 + 256 on this stack; the task's 136 + 1024 on its own.
// rules: SLV-257, SLV-256
// expect-stack: <= 336 bytes (frames from
// expect-thread: : stack <= 1160 bytes (frames from
// expect: silver: assuming compiler-inserted calls use <= 64, std::async, std::future::get, std::future::wait, the async task start routine uses <= 1024, the library's part of std::async uses <= 256, thread stacks of 2048 bytes
int run() {
  auto f = std::async(std::launch::async, leaf, 1);
  f.wait();
  return f.get();
}

// big's 1352 + 1024 is over the thread stack.
// rules: SLV-257, SLV-256
// expect-stack: <= 336 bytes (frames from
// expect-thread: : stack <= 2376 bytes (frames from
// expect: stone: not silver (stack limit): thread at
int heavy() {
  auto f = std::async(std::launch::async, big, 5);
  return f.get();
}

// A deferred task may run at get(): no bound.
// rules: SLV-257, SLV-256
// expect-stack: unknown (
// expect: stone: not silver (stack limit): no stack bound with --stack-limit 1024
int later() {
  auto f = std::async(std::launch::deferred, leaf, 1);
  return f.get();
}
