# HLP-FAST-BREAK-1: fixed work where the loop could stop

**When you see it**, on stderr, for a function that may well be silver:

- `note: 'scan_block' does nothing once 's.done' holds, but the loop still runs every round;
  letting it return false then, with 'if (!scan_block(...)) break;', may be faster`

**Why:** the loop is proved by induction (SLV-125): each round is one call of a step function.
Here the step starts with `if (s.done) return;`. Once the flag is set, every further round
returns at once, but the loop still runs to the end of the data. The proof is not concerned;
the program does all the work every time. In one decoder this made decoding 6 to 14 times
slower (SLV-142).

**Instead:** let the step say when it is done, and leave the loop then. This is still the
induction form.

```cpp
// before
void scan_block(std::size_t k, std::span<const std::uint8_t, 4> block, Scan& s) {
  PORK_PRE(k <= kMax && s.count <= k);
  PORK_POST(void, s.count <= k + 4);
  if (s.done) return;
  ...
}
for (std::size_t k = 0; k + 4 <= in.size(); k += 4) scan_block(k, in.subspan(k).first<4>(), s);

// after
bool scan_block(std::size_t k, std::span<const std::uint8_t, 4> block, Scan& s) {
  PORK_PRE(k <= kMax && s.count <= k);
  PORK_POST(bool, s.count <= k + 4);
  ...  // return false where it set s.done
  return true;
}
for (std::size_t k = 0; k + 4 <= in.size(); k += 4)
  if (!scan_block(k, in.subspan(k).first<4>(), s)) break;
```

**Not a fix:** a fixed number of rounds, or an unrolled loop, to get rid of the flag; the
loop is no longer proved by induction then.

**See also:** SLV-125, SLV-142, [Writing code that Silver can prove](../provable_code.md)
sections 12 and 14. `--hints=no` leaves the note out.
