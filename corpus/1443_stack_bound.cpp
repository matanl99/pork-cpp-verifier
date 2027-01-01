// SLV-250 to SLV-253: the stack bound of Silver verdicts, from the frames in
// 1443_stack_bound.frames (written by hand in clang's form, as a build would)
// and the summary data in 1443_stack_bound.stack.txt (inserted 64).
// pork-args: --silver --unwind=12
#include <pork/annotations.hpp>

// 264 + max(128, 8 + 64).
// rules: SLV-250, SLV-251, SLV-253
// expect-stack: <= 392 bytes (frames from
// expect: silver: compiler-inserted calls use <= 64
int leaf(int x) {
  PORK_PRE(x < 1000);
  return x + 1;
}

// 264 + max(128, 72, 8 + 392): the call of leaf counts once more even when
// it is inlined.
// rules: SLV-251, SLV-253
// expect-stack: <= 664 bytes (frames from
// expect: silver: compiler-inserted calls use <= 64
int mid(int x) {
  PORK_PRE(0 <= x && x < 100);
  return leaf(x) * 2;
}

// The proof's rounds: max(--unwind 12, N + G = 8 + 16) + 1 = 25 (SLV-86),
// so 25 * (136 + 8) + 128.
// rules: SLV-252, SLV-253
// expect-stack: <= 3728 bytes (frames from
// expect: silver: compiler-inserted calls use <= 64
int rec(int n) {
  PORK_PRE(0 <= n && n <= 10);
  if (n == 0) return 0;
  return rec(n - 1) + 1;
}

// No frame of its own: as a root it has no bound.
// rules: SLV-251, SLV-253
// expect-stack: unknown (no frame for inl)
// expect: silver
int inl(int x) {
  PORK_PRE(x < 1000);
  return x;
}

// inl has no frame line: its frame counts 0, as an assumption.
// 40 + max(128, 72, 8 + (0 + 128)).
// rules: SLV-251, SLV-253
// expect-stack: <= 176 bytes (frames from
// The assumptions are sorted, and the frames' path comes first or not.
// expect: silver: has every frame (no frame for inl)
int outer(int x) {
  PORK_PRE(x < 1000);
  return inl(x);
}

// A dynamic frame has no bound.
// rules: SLV-250, SLV-253
// expect-stack: unknown (frame of dyn is not static)
// expect: silver
int dyn(int x) {
  PORK_PRE(x < 1000);
  return x;
}

// Below Silver: no stack line.
// rules: SLV-253
// expect: stone: not silver
int quotient(int a, int b) { return a / b; }
