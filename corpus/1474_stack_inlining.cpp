// pork-args: --silver --stack-limit=24K
//
// On x86-64, Clang 23 -O2 -fstack-usage emits the same three frame
// records with and without -fno-inline-functions. Only the latter build
// calls big_frame from calls_big. The other branch needs its own buffer.

// rules: SLV-250, SLV-251
// expect-stack: <= 16536 bytes (frames from
// expect: silver: compiler-inserted calls use <= 64
unsigned big_frame(unsigned x) {
  unsigned buf[4096]{};
  buf[x & 4095u] = x;
  return buf[(x + 1u) & 4095u] + buf[x & 4095u];
}

// rules: SLV-251
// expect-stack: <= 128 bytes (frames from
// expect: silver: compiler-inserted calls use <= 64
unsigned small_frame(unsigned x) { return x ^ 1u; }

// Keep the call even though the frames match. The bound is
// 16408 + 8 + max(16536, 128), so a 24 KiB limit cannot be proved.
// rules: SLV-251, SLV-256
// expect-stack: <= 32952 bytes (frames from
// expect: stone: not silver (stack limit): stack bound 32952 bytes exceeds --stack-limit 24576
unsigned calls_big(unsigned x) {
  if (x & 1u) return big_frame(x) + small_frame(x);
  unsigned buf[4096]{};
  buf[x & 4095u] = x;
  return buf[(x + 2u) & 4095u] ^ x;
}
