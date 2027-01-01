// SLV-256, SLV-257: --stack-limit and the stacks of threads, from the frames
// in 1447_stack_limit.frames (written by hand in clang's form, as a build
// would; the library's inline functions have no line, an assumption) and the
// summary data in 1447_stack_limit.stack.txt (inserted 64, thread 1024, and
// the library functions without a body).
// pork-args: --silver --unwind=12 --stack-limit=512 --thread-stack=2K
#include <pork/annotations.hpp>
#include <future>
#include <thread>

// 264 + max(128, 8 + 64): within the limit.
// rules: SLV-256, SLV-253
// expect-stack: <= 392 bytes (frames from
// expect: silver: compiler-inserted calls use <= 64
int leaf(int x) {
  PORK_PRE(x < 1000);
  return x + 1;
}

// 264 + 8 + 392 is over 512: not silver, and the bound is still shown.
// rules: SLV-256
// expect-stack: <= 664 bytes (frames from
// expect: stone: not silver (stack limit): stack bound 664 bytes exceeds --stack-limit 512
int mid(int x) {
  PORK_PRE(0 <= x && x < 100);
  return leaf(x) * 2;
}

// No frame of its own: an unknown bound fails the limit.
// rules: SLV-256
// expect-stack: unknown (no frame for inl)
// expect: stone: not silver (stack limit): no stack bound with --stack-limit 512: no frame for inl
int inl(int x) {
  PORK_PRE(x < 1000);
  return x;
}

// Not silver for another reason: no stack line.
// rules: SLV-256, SLV-253
// expect: stone: not silver (error)
int quotient(int a, int b) { return a / b; }

// 1224 + 128: alone over the limit as well.
// rules: SLV-256
// expect-stack: <= 1352 bytes (frames from
// expect: stone: not silver (stack limit): stack bound 1352 bytes exceeds --stack-limit 512
int big(int k) {
  PORK_PRE(0 <= k && k < 299);
  int scratch[300] = {};
  scratch[k] = 1;
  return scratch[k] + scratch[k + 1];
}

// The thread runs the lambda on a stack of its own: 24 + 8 + 392, plus the
// start routine's 1024, within --thread-stack=2K. run's own bound does not
// include the lambda.
// rules: SLV-257, SLV-256
// expect-stack: <= 
// expect-thread: : stack <= 1448 bytes (frames from
// expect: silver: the thread start routine uses <= 1024, the unwinder uses <= 0, thread stacks of 2048 bytes
void run() {
  std::thread t([] { (void)leaf(2); });
  t.join();
}

// big's 1352 + 1024 is over the thread stack: a failure of heavy.
// rules: SLV-257, SLV-256
// expect-stack: <= 
// expect-thread: : stack <= 2376 bytes (frames from
// expect: stone: stack bound 2376 bytes exceeds the thread stack 2048
void heavy() {
  std::thread t(big, 5);
  t.join();
}

// A deferred task may run here, at get(): no bound, which fails the limit
// (the first unknown in source order is named, here maybe another one).
// rules: SLV-257, SLV-256
// expect-stack: unknown (
// expect: stone: not silver (stack limit): no stack bound with --stack-limit 512
int later() {
  auto f = std::async(std::launch::deferred, leaf, 1);
  return f.get();
}

// heavy's thread runs whenever outer runs: outer's own bound (56 + 8 +
// heavy's) is within the limit, the thread is not.
// rules: SLV-257, SLV-256
// expect-stack: <= 
// expect-thread: (in heavy): stack <= 2376 bytes (frames from
// expect: stone: (in heavy): stack bound 2376 bytes exceeds the thread stack 2048
void outer() { heavy(); }
