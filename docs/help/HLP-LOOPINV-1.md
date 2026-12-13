# HLP-LOOPINV-1: the step does not keep its own precondition

**When you see it**, in a loop whose round is one call of a step function:

- `not silver: loop invariant: the postcondition of 'add_block' keeps its precondition`
- `not silver: precondition of 'add_block'` at the call in the loop

**Why:** Silver proves such a loop by induction (SLV-125). The step's precondition is the
loop invariant: it must hold before the first round, and the step's postcondition for round
`k` must give the precondition for the next round.

**Instead:** state the bound in terms of `k`, how far the loop has come, so that the
postcondition is the precondition with `k` replaced by the next `k`.

```cpp
// before: true, but says nothing about the next round
bool add_block(std::size_t k, std::span<const std::uint8_t, 4> block, Sum& s) {
  PORK_PRE(k <= kMax && s.total <= (k << 8));
  PORK_POST(bool, s.total <= (kMax << 8) + 1024);
  ...
}

// after: the precondition for k + 4
bool add_block(std::size_t k, std::span<const std::uint8_t, 4> block, Sum& s) {
  PORK_PRE(k <= kMax && s.total <= (k << 8));
  PORK_POST(bool, s.total <= ((k + 4) << 8));
  ...
}
```

The caller also needs a bound on the size (`PORK_PRE(in.size() <= kMax)`), or the
precondition fails past `kMax`.

**Not a fix:** a precondition that the loop cannot meet, or a fixed number of rounds instead
of the loop.

**See also:** SLV-125, [Writing code that Silver can prove](../provable_code.md) section 12.
