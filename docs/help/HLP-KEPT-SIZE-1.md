# HLP-KEPT-SIZE-1: a step that may change the size of the loop's container keeps a loop from induction

**When you see it**, on stderr, for a loop whose rounds are calls of a step function:

- `note: the loop is unrolled, not proved by induction (SLV-125): 'put_slice' gets 'out', the container of the loop's condition, by reference, and its contract does not keep the size; add 'PORK_UNCHANGED(out.size());' to 'put_slice'`

Often together with `loop proof reached the unrolling limit of 64 steps (raise --unwind)`, or a verdict that
holds only up to `--vector-bound` elements.

**Why:** a loop in the form of SLV-125 is proved by induction over the step's contract: a round
starts from any position below the size in the loop's condition. A step that gets that container
by reference may resize it, and then the bound of the next round is another one. pork takes the
container as the loop's data only when the step's contract says its size stays. Nothing else
keeps this loop from the form.

**Instead:** state in the step's contract that it keeps the size. pork proves that line in the
step, and the loop goes by induction, for any size.

```cpp
// before
bool decode_slice(std::vector<std::uint8_t>& out, std::size_t from) {
  PORK_PRE(from <= out.size());
  PORK_POST(bool, true);
  ...
}
for (std::size_t from = 0; from < out.size(); from += 16)
  if (!decode_slice(out, from)) return false;

// after
bool decode_slice(std::vector<std::uint8_t>& out, std::size_t from) {
  PORK_PRE(from <= out.size());
  PORK_UNCHANGED(out.size());
  PORK_POST(bool, true);
  ...
}
```

`out.size() == PORK_OLD(out.size())` as a conjunct of `PORK_POST` says the same. A `std::array`
keeps its size by its type and needs neither.

**Not a fix:** a larger `--unwind`; the proof then grows with every round.

See also: SLV-125, SLV-49, HLP-WHOLE-SPAN-1.
