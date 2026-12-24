# HLP-WHOLE-SPAN-1: a writable span passed whole keeps a loop from induction

**When you see it**, on stderr, for a loop whose rounds are calls of a step function:

- `note: the loop is unrolled, not proved by induction (SLV-125): 'out', a std::span whose
  elements … may write, is passed whole; pass the container of the loop's condition by value,
  or a part of it`

Often together with `loop proof reached the unrolling limit of 64 steps (raise --unwind)` on the function.

**Why:** a loop in the form of SLV-125 is proved by induction over the step's contract: a round
starts from any position, with what earlier rounds wrote given new values. For a std::span<T>
the step gets, pork has to know which elements the rounds write. It knows that for two forms:
the span of the loop's condition itself, passed by value (the round writes its elements, the size
stays), and a part of it (`out.subspan(k).first<M>()`). Another span passed whole, or one passed
by reference, is neither, so the loop is unrolled as any other loop, and the proof stops at the
model's bound on rounds.

**Instead:** loop over the span the step writes, and pass it by value, or give the step a part
of it. Spans the step only reads (`std::span<const T>`) can be passed whole.

```cpp
// before: the loop runs over src, the step writes all of out
bool put(std::size_t k, std::span<const std::uint8_t> src, std::span<std::uint8_t> out);
for (std::size_t k = 0; k < src.size(); ++k)
  if (!put(k, src, out)) return false;

// after: the loop runs over out, the span the step writes
bool put(std::size_t k, std::span<const std::uint8_t> src, std::span<std::uint8_t> out);
for (std::size_t k = 0; k < out.size(); ++k)
  if (!put(k, src, out)) return false;

// or: each round gets the byte it writes
bool put(std::size_t k, std::span<const std::uint8_t> src, std::span<std::uint8_t, 1> byte);
for (std::size_t k = 0; k + 1 <= out.size(); k += 1)
  if (!put(k, src, out.subspan(k).first<1>())) return false;
```

With the part, `out` has any size (SLV-125); passed whole, it has at most `--vector-bound`
elements, but the number of rounds is no longer a bound.

**Not a fix:** a larger `--unwind`; the proof then grows with every round.

See also: SLV-125, SLV-129, HLP-FAST-BREAK-1.
