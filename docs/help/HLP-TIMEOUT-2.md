# HLP-TIMEOUT-2: the prover timed out on a loop that runs as the inputs say

**When you see it:**

- `not silver: prover failed: cbmc timed out after 10 s; the loop at line … runs as often as the
  inputs say: a precondition that bounds them makes the proof smaller (SLV-16)`
- the same with `the recursive call at line …`

A location such as `the loop at parse.cpp:123 (in integer)` identifies a
loop in a function whose body the proof includes. For a function in the
same file, Pork shows the line and function name.

**Why:** the number of iterations of that loop, or the depth of that recursion, depends on the
inputs, and nothing bounds them. The prover unrolls it as far as `--unwind` and checks every
iteration for every input. Euclid's algorithm is one example: for any two 32-bit numbers it ends
within 47 steps, but each step is a division that the prover handles bit by bit, so the proof
grows too large. More time seldom helps. A loop over a container or a span is never named: it
ends within the model's sizes, so a timeout there gets HLP-TIMEOUT-1 (more time) instead.

Try `--silver-induction-stats` to see which fraction of the loops matched
an induction form. For a parser that also builds error messages, consider
moving just the digit loop into a helper with a contract. See
[one expensive operation per function](../provable_code.md#one-expensive-operation-per-function).

**Instead:** state the range of inputs that the callers need, as a precondition. The proof then
covers that range and no more.

```cpp
// before: timed out after 10 s
unsigned gcd(unsigned a, unsigned b) { return b == 0 ? a : gcd(b, a % b); }

// after: silver
unsigned gcd(unsigned a, unsigned b) {
  PORK_PRE(a <= 1000 && b <= 1000);
  return b == 0 ? a : gcd(b, a % b);
}
```

A loop that counts to a parameter (`for (unsigned i = 0; i < n; ++i)`) can be bounded in the
same way (`PORK_PRE(n <= 64)`), or written in the induction form (SLV-125), so that it is not
unrolled at all.

**Another option.** If the algorithm has a constant iteration limit for
all supported inputs, put that limit in the loop header. Keep the original
exit test as a `break`. This lets the prover use a small bound while the
callers keep the same input range.

```cpp
std::uint32_t gcd(std::uint32_t a, std::uint32_t b) {
  for (int round = 0; round < 48; ++round) {
    if (b == 0) break;
    const auto remainder = a % b;
    a = b;
    b = remainder;
  }
  return a;
}
```

Silver can check that the executed rounds are safe. Whether 48 rounds
always finish Euclid's algorithm is a separate property. Justify the
bound or check a contract that establishes completion before using the
result.

**Not a fix:** a bound that is tighter than what the callers pass. Their calls are then
rejected for the precondition, which is correct, but it moves the problem to the callers.

**See also:** SLV-16, SLV-89, SLV-125, [HLP-TIMEOUT-1](HLP-TIMEOUT-1.md),
[Writing code that Silver can prove](../provable_code.md).
