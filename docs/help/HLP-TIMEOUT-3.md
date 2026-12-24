# HLP-TIMEOUT-3: the prover timed out on a product of two values

**When you see it:**

- `not silver: prover failed: cbmc timed out after 10 s (raise --silver-timeout); the product at
  line … multiplies two values that the inputs choose: a precondition that bounds one of them
  makes the proof smaller (SLV-192)`

**Why:** a prover handles an integer product bit by bit. A product with a constant is cheap. A
product of two values that the inputs choose is not, and a proof that relates two such products
is among the hardest there are: that multiplying in two halves gives the whole product is not
proved in minutes even for two 16-bit values, with any of the solvers. More time seldom helps.

**Instead:** state the values the callers pass, as a precondition. A few listed values, a small
bound on one operand, or a bound on the product all work.

```cpp
// before: timed out, also after 120 s
std::uint64_t times(std::uint64_t x, std::uint32_t y) {
  PORK_POST(std::uint64_t r, r == x * y);
  const std::uint64_t lo = (x & 0xFFFFFFFFu) * y;
  const std::uint64_t hi = (x >> 32) * y;
  return lo + (hi << 32);
}

// after: silver. The callers pass 5 or 10.
std::uint64_t times(std::uint64_t x, std::uint32_t y) {
  PORK_PRE(y == 5 || y == 10);
  PORK_POST(std::uint64_t r, r == x * y);
  const std::uint64_t lo = (x & 0xFFFFFFFFu) * y;
  const std::uint64_t hi = (x >> 32) * y;
  return lo + (hi << 32);
}
```

What was measured with the default 10 s on this function: `y <= 10` is proved and `y <= 100` is
not; `x <= 1000000` is proved, since the high half is then zero; `x <= 100000 && x * y <= 100000`
is proved.

**Not a fix:** a bound tighter than what the callers pass. Their calls are then rejected for the
precondition. If the function must hold for every value, the proof is out of reach today: keep
the function small, with a contract, so that the callers are still proved.

**See also:** SLV-192, SLV-89, [HLP-TIMEOUT-1](HLP-TIMEOUT-1.md),
[HLP-TIMEOUT-2](HLP-TIMEOUT-2.md).
