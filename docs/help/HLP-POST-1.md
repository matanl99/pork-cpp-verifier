# HLP-POST-1: a postcondition that says too little for its caller

**When you see it:**

- `not silver: … (with the body of 'reset' in place of its contract the proof holds: its
  postcondition says too little)`

**Why:** a caller of a function with `PORK_POST` or `PORK_UNCHANGED` is proved with the
contract, not the body: after the call, all the caller knows is what the postcondition says,
and that everything the function may write has some value. Here the proof failed that way,
then pork proved the caller again with the body of `reset` in its place, and that held
(SLV-143). The body does what the caller needs, but the postcondition does not say it.

**Instead:** say in the postcondition what the caller needs: the value the function sets, or
what it leaves as it was (`PORK_OLD`, `PORK_UNCHANGED`). Silver proves the stronger
postcondition against the body too.

```cpp
// before
void reset(Counter& c) {
  PORK_POST(void, c.limit == PORK_OLD(c.limit));
  c.count = 0;
}

// after
void reset(Counter& c) {
  PORK_POST(void, c.count == 0 && c.limit == PORK_OLD(c.limit));
  c.count = 0;
}
```

**Not a fix:** removing the contract, so that callers take the body: that works for one
caller, but every caller's proof then includes the body, and a postcondition is what keeps
long proofs short.

**See also:** SLV-18, SLV-143, HLP-RELIES-1 (a postcondition that is not proved),
[Writing code that Silver can prove](../provable_code.md) section 9.
