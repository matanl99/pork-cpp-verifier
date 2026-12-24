# HLP-TIMEOUT-1: the prover gave no answer

**When you see it:**

- `not silver: prover failed: cbmc timed out after 10 s (raise --silver-timeout)`, with ⏳
  after the first mark on a terminal
- the function is listed last on stderr among those without an answer

**Why:** no answer is neither a proof nor an error (SLV-89). The proof was too large for the
time or memory given.

If the diagnostic says `within PORK_PROVED_FOR(ticks <= 60)`, the
restricted attempt also ran out of resources. Consider a narrower range
only if it still covers the inputs you need. Otherwise give the proof more
time or simplify it. A successful restricted proof gives no guarantee
outside its range. The earlier full attempt can miss errors there.

**Instead:** make the proof smaller before raising the limits.

- If the safety proof with a postcondition times out, try the same function
  without that postcondition in a scratch copy. If the run-time checks pass,
  restore the postcondition and isolate the calculation it needs. Keep the
  original contract when checking callers.
- For floating-point scaling, try one coordinate per helper with a contract
  on the result. See [one expensive operation per function](../provable_code.md#one-expensive-operation-per-function)
  for measured examples with division, digit parsing and multiplication.
- One loop per function, with the loop body in a function of its own with a contract.
- A contract on every function that is called, so the caller does not prove its body again.
- Use `--silver-induction-stats` to check how many loops matched an
  induction form and how many needed an unrolled retry.
- The induction form for long loops (SLV-125), so the loop is not unrolled.
- Cheap contracts: a shift instead of a multiplication, for example.

```cpp
// before: timed out after 10 s
PORK_PRE(k <= kMax && s.total <= k * 255);
PORK_POST(bool, s.total <= (k + 4) * 255);

// after: proved at once
PORK_PRE(k <= kMax && s.total <= (k << 8));
PORK_POST(bool, s.total <= ((k + 4) << 8));
```

Then try once with more time for that function alone:
`--silver-function=add_block --silver-effort=thorough`.

**Not a fix:** a precondition that only narrows the inputs to make the proof small, when the
callers need the wider range.

**See also:** SLV-89, SLV-125,
[Writing code that Silver can prove](../provable_code.md) sections 2, 7 and 12.
